/* charOS /boot/apps/wbox64: cok cagrili applet'ler (busybox benzeri).
 * Applet secimi: argv[0] basename'i (/bin/mkdir, mkdir, /boot/apps/wbox64)
 * veya "wbox64 <applet> ..." / "box <applet> ...".
 * Basit bosluk ayrimi: wsh64 kelimeleri zaten genisletilmis gonderir;
 * tirnak/oksuz kacis yeniden yorumlanmaz. */
#include "user64/charos64.h"
#include "wutil.h"

static char g_buf[65536];
static int g_out_fail;

/* Kisa yazim/PTY/boru dolu donusu (0) ve EINTR/EAGAIN'a karsi tam yazim.
 * Sinirli tekrar: okumayan okuyucuda surekli kilitlenmeyi onler. */
static int write_all(int fd, const char *buf, int len) {
    int off = 0, zero_retries = 0, err_retries = 0;
    while (off < len) {
        long w = u_write_fd(fd, buf + off, (unsigned long)(len - off));
        if (w > 0) { off += (int)w; zero_retries = 0; err_retries = 0; continue; }
        if (w == 0) {
            if (++zero_retries > 300) return -1;
            u_sleep_ms(1);
            continue;
        }
        if (w == -4 || w == -11) {
            if (++err_retries > 300) return -1;
            u_sleep_ms(1);
            continue;
        }
        return -1;
    }
    return 0;
}
static void out_fail(void) { g_out_fail = 1; }
static void out_s(const char *s) {
    if (!s) return;
    if (write_all(1, s, (int)u_strlen(s)) != 0) out_fail();
}
static void out_c(char c) { if (write_all(1, &c, 1) != 0) out_fail(); }
static void out_nl(void) { out_s("\n"); }
static void err_s(const char *s) {
    if (!s) return;
    (void)write_all(2, s, (int)u_strlen(s));
}
static void err_nl(void) { err_s("\n"); }

/* wbox64: <applet>: <parca>... */
static void app_err(const char *app, const char *a, const char *b, const char *c) {
    err_s("wbox64: ");
    err_s(app);
    err_s(": ");
    if (a) err_s(a);
    if (b) err_s(b);
    if (c) err_s(c);
    err_nl();
}
static void usage_err(const char *app, const char *msg) {
    app_err(app, msg, 0, 0);
}

static int read_all(const char *path, char *buf, int cap) {
    long fd = u_open(path, O_RDONLY);
    if (fd < 0) return -1;
    int n = 0, retries = 0;
    while (n < cap) {
        long r = u_read_fd((int)fd, buf + n, (unsigned long)(cap - n));
        if (r == 0) { (void)u_close((int)fd); return n; }
        if (r < 0) {
            if (r == -4 || r == -11) {
                if (++retries > 300) { (void)u_close((int)fd); return -1; }
                u_sleep_ms(1); continue;
            }
            (void)u_close((int)fd);
            return -1;
        }
        retries = 0;
        n += (int)r;
    }
    /* Tam kapasite doldu: fazladan bayt varsa sessiz kirpma yerine hata. */
    char extra;
    for (int tries = 0; tries < 300; tries++) {
        long r = u_read_fd((int)fd, &extra, 1);
        if (r == 0) { (void)u_close((int)fd); return n; }
        if (r > 0) { (void)u_close((int)fd); return -2; }
        if (r != -4 && r != -11) break;
        u_sleep_ms(1);
    }
    (void)u_close((int)fd);
    return -1;
}
static void read_fail(const char *app, const char *path, int rc) {
    if (rc == -2) app_err(app, path, " cok buyuk (64KB siniri)", 0);
    else app_err(app, path, " okunamadi", 0);
}
static int file_write(const char *path, const char *buf, int len) {
    long fd = u_open(path, O_WRONLY | O_CREAT | O_TRUNC);
    if (fd < 0) return -1;
    int r = write_all((int)fd, buf, len);
    (void)u_close((int)fd);
    return r;
}
static const char *base_name(const char *p) {
    const char *b = p;
    for (const char *s = p; *s; s++) if (*s == '/') b = s + 1;
    return b;
}
static void join_path(char *out, int cap, const char *base, const char *name) {
    int o = 0;
    for (int i = 0; base[i] && o < cap - 1; i++) out[o++] = base[i];
    if (o == 0) { /* bos taban */ }
    else if (out[o - 1] != '/' && o < cap - 1) out[o++] = '/';
    for (int i = 0; name[i] && o < cap - 1; i++) out[o++] = name[i];
    out[o] = 0;
}
/* Sozdizimsel yol normalizasyonu: //, /./ ve /../ katmanlari. */
static void normalize_path(const char *in, char *out, int cap) {
    int abs = (in && in[0] == '/');
    int o = 0;
    if (abs && cap > 1) out[o++] = '/';
    const char *p = in ? in : "";
    while (*p) {
        while (*p == '/') p++;
        if (!*p) break;
        const char *s = p;
        while (*p && *p != '/') p++;
        int len = (int)(p - s);
        if (len == 1 && s[0] == '.') continue;
        if (len == 2 && s[0] == '.' && s[1] == '.') {
            if (o > (abs ? 1 : 0)) {
                int end = o;
                while (end > 0 && out[end - 1] != '/') end--;
                o = (end > 0) ? end - 1 : 0;
                if (abs && o == 0) out[o++] = '/';
            }
            continue;
        }
        if (o > 0 && out[o - 1] != '/' && o < cap - 1) out[o++] = '/';
        for (int i = 0; i < len && o < cap - 1; i++) out[o++] = s[i];
    }
    if (o == 0) {
        if (cap > 1) { out[0] = abs ? '/' : '.'; out[1] = 0; }
        else if (cap > 0) out[0] = 0;
        return;
    }
    out[o] = 0;
}

/* ---- applet'ler ---- */

static int mkdir_one(const char *path) {
    struct stat st;
    if (u_stat(path, &st) == 0) return st.st_type == 2 ? 0 : -1;
    return u_fs_mkdir(path);
}
static int mkdir_parents(const char *path) {
    char cur[128]; int o = 0;
    if (!path || path[0] != '/') return -1;
    for (int i = 0; path[i]; i++) {
        if (o >= (int)sizeof(cur) - 1) return -1;
        cur[o++] = path[i];
        if (path[i] != '/' || i == 0) continue;
        cur[o] = 0;
        if (mkdir_one(cur) != 0) return -1;
    }
    if (o == 0) return -1;
    cur[o] = 0;
    return mkdir_one(cur);
}
static int app_mkdir(int argc, char **argv) {
    int parents = 0, first = 0, rc = 0, any = 0;
    while (first < argc && argv[first][0] == '-') {
        if (wu_eq(argv[first], "-p")) { parents = 1; first++; continue; }
        app_err("mkdir", argv[first], " desteklenmez", 0);
        return 2;
    }
    for (int i = first; i < argc; i++) {
        any = 1;
        char path[128];
        wu_resolve(argv[i], path, sizeof(path));
        int r = parents ? mkdir_parents(path) : u_fs_mkdir(path);
        if (r != 0) {
            app_err("mkdir", path, " olusturulamadi", 0);
            rc = 1;
        }
    }
    if (!any) { usage_err("mkdir", "eksik arguman"); return 2; }
    return rc;
}

static int app_rmdir(int argc, char **argv) {
    if (argc < 1) { usage_err("rmdir", "eksik arguman"); return 2; }
    int rc = 0;
    for (int i = 0; i < argc; i++) {
        if (argv[i][0] == '-') {
            app_err("rmdir", argv[i], " desteklenmez", 0);
            return 2;
        }
        char path[128];
        wu_resolve(argv[i], path, sizeof(path));
        if (u_fs_rmdir(path) != 0) {
            app_err("rmdir", path, " kaldirilamadi", 0);
            rc = 1;
        }
    }
    return rc;
}

static int remove_ok(const char *path) {
    err_s("wbox64: remove "); err_s(path); err_s("? ");
    char c = 0;
    long r = u_read_fd(0, &c, 1);
    return r == 1 && (c == 'y' || c == 'Y');
}
static int rm_tree(const char *path, int recursive, int force, int interactive) {
    char ltarget[160];
    if (u_readlink(path, ltarget, sizeof(ltarget) - 1) >= 0) {
        if (interactive && !remove_ok(path)) return 0;
        if (u_fs_unlink(path) != 0) {
            if (force) return 0;
            app_err("rm", path, " silinemedi", 0);
            return 1;
        }
        return 0;
    }
    struct stat st;
    if (u_stat(path, &st) != 0) {
        if (force) return 0;
        app_err("rm", path, " silinemedi", 0);
        return 1;
    }
    if (st.st_type != 2) {
        if (interactive && !remove_ok(path)) return 0;
        if (u_fs_unlink(path) != 0) {
            if (force) return 0;
            app_err("rm", path, " silinemedi", 0);
            return 1;
        }
        return 0;
    }
    if (!recursive) {
        app_err("rm", path, " bir dizin (-r gerekli)", 0);
        return 1;
    }
    if (interactive && !remove_ok(path)) return 0;
    int rc = 0;
    for (;;) {
        long fd = u_open(path, O_RDONLY | O_DIRECTORY);
        if (fd < 0) {
            if (force) return 0;
            app_err("rm", path, " acilamadi", 0);
            return 1;
        }
        char name[128];
        int got = 0, rerr = 0;
        for (;;) {
            long r = u_readdir((int)fd, name, sizeof(name) - 1);
            if (r == 0) break;
            if (r < 0) { rerr = 1; break; }
            name[r] = 0;
            if (wu_eq(name, ".") || wu_eq(name, "..")) continue;
            got = 1;
            break;
        }
        (void)u_close((int)fd);
        if (rerr) { rc = 1; break; }
        if (!got) break;
        char full[256];
        join_path(full, sizeof(full), path, name);
        if (rm_tree(full, 1, force, interactive) != 0) { rc = 1; break; }
    }
    if (u_fs_rmdir(path) != 0) {
        if (!force) { app_err("rm", path, " silinemedi", 0); rc = 1; }
    }
    return rc;
}
static int app_rm(int argc, char **argv) {
    int recursive = 0, force = 0, interactive = 0, first = 0, rc = 0, any = 0;
    while (first < argc && argv[first][0] == '-') {
        const char *o = argv[first];
        if (o[1] == 0) break; /* "-" tek basina dosya adi */
        for (int k = 1; o[k]; k++) {
            if (o[k] == 'r' || o[k] == 'R') recursive = 1;
            else if (o[k] == 'i') interactive = 1;
            else if (o[k] == 'f') { force = 1; interactive = 0; }
            else { app_err("rm", argv[first], " desteklenmez", 0); return 2; }
        }
        first++;
    }
    for (int i = first; i < argc; i++) {
        any = 1;
        char path[128];
        wu_resolve(argv[i], path, sizeof(path));
        if (rm_tree(path, recursive, force, interactive) != 0) rc = 1;
    }
    if (!any) {
        if (force) return 0;
        usage_err("rm", "eksik arguman");
        return 2;
    }
    return rc;
}

static int app_touch(int argc, char **argv) {
    if (argc < 1) { usage_err("touch", "eksik arguman"); return 2; }
    int rc = 0;
    for (int i = 0; i < argc; i++) {
        if (argv[i][0] == '-') {
            app_err("touch", argv[i], " desteklenmez", 0);
            return 2;
        }
        char path[128];
        wu_resolve(argv[i], path, sizeof(path));
        long fd = u_open(path, O_WRONLY | O_CREAT);
        if (fd < 0) {
            app_err("touch", path, " olusturulamadi", 0);
            rc = 1;
            continue;
        }
        (void)u_close((int)fd);
    }
    return rc;
}

static int overwrite_ok(const char *dst) {
    err_s("wbox64: overwrite "); err_s(dst); err_s("? ");
    char c = 0;
    long r = u_read_fd(0, &c, 1);
    return r == 1 && (c == 'y' || c == 'Y');
}
struct cp_opts { int recursive, interactive, no_clobber, update, preserve, hardlink, symlink, no_deref, backup; };
static int files_equal(const char *a, int alen, const char *path_b) {
    long fd = u_open(path_b, O_RDONLY);
    if (fd < 0) return 0;
    int n = 0, same = 1;
    char tmp[128];
    for (;;) {
        long r = u_read_fd((int)fd, tmp, sizeof(tmp));
        if (r == 0) break;
        if (r < 0) { if (r == -11 || r == -4) { u_sleep_ms(1); continue; } same = 0; break; }
        if (n + (int)r > alen) { same = 0; break; }
        for (long k = 0; k < r; k++) if (tmp[k] != a[n + k]) { same = 0; break; }
        if (!same) break;
        n += (int)r;
    }
    (void)u_close((int)fd);
    return same && n == alen;
}
static int cp_backup(const char *dst) {
    char bak[256];
    int n = 0;
    while (dst[n] && n < 253) { bak[n] = dst[n]; n++; }
    bak[n++] = '~'; bak[n] = 0;
    (void)u_fs_unlink(bak);
    if (u_fs_rename(dst, bak) != 0) {
        app_err("cp", dst, " yedeklenemedi", 0);
        return 1;
    }
    return 0;
}
static int copy_file(const char *src, const char *dst, const struct cp_opts *o) {
    struct stat st, sst;
    int dexists = (u_stat(dst, &st) == 0);
    if (o->no_clobber && dexists) return 0;
    if (dexists && o->interactive) {
        if (!overwrite_ok(dst)) return 0;
    }
    if (dexists && st.st_type == 2) {
        app_err("cp", dst, " hedef bir dizin", 0);
        return 1;
    }
    if (u_stat(src, &sst) != 0) { app_err("cp", src, " okunamadi", 0); return 1; }
    int n = read_all(src, g_buf, (int)sizeof(g_buf));
    if (n < 0) { read_fail("cp", src, n); return 1; }
    if (o->update && dexists) {
        if (sst.st_mtime <= st.st_mtime) return 0;
    }
    if (dexists && o->backup) {
        if (cp_backup(dst) != 0) return 1;
        dexists = 0;
    }
    if (file_write(dst, g_buf, n) != 0) {
        app_err("cp", dst, " yazilamadi", 0);
        return 1;
    }
    if (o->preserve) {
        (void)u_fs_chmod(dst, (unsigned long)(sst.st_mode & 0777u));
        (void)u_fs_chown(dst, sst.st_uid, sst.st_gid);
        (void)u_utime(dst, sst.st_mtime);
    }
    return 0;
}
static int copy_dir_to(const char *src, const char *dst, const struct cp_opts *o) {
    struct stat st, sst;
    int dexists = (u_stat(dst, &st) == 0);
    if (u_stat(src, &sst) != 0) { app_err("cp", src, " okunamadi", 0); return 1; }
    if (dexists) {
        if (st.st_type != 2) {
            if (o->no_clobber) return 0;
            app_err("cp", dst, " hedef dizin degil", 0);
            return 1;
        }
    } else if (u_fs_mkdir(dst) != 0) {
        app_err("cp", dst, " olusturulamadi", 0);
        return 1;
    }
    if (o->preserve && !o->no_clobber)
        (void)u_fs_chmod(dst, (unsigned long)(sst.st_mode & 0777u));
    long fd = u_open(src, O_RDONLY | O_DIRECTORY);
    if (fd < 0) { app_err("cp", src, " acilamadi", 0); return 1; }
    int rc = 0, rerr = 0;
    char name[128];
    for (;;) {
        long r = u_readdir((int)fd, name, sizeof(name) - 1);
        if (r == 0) break;
        if (r < 0) { rerr = 1; break; }
        name[r] = 0;
        if (wu_eq(name, ".") || wu_eq(name, "..")) continue;
        char sfull[256], dfull[256];
        join_path(sfull, sizeof(sfull), src, name);
        join_path(dfull, sizeof(dfull), dst, name);
        struct stat cs;
        if (u_stat(sfull, &cs) != 0) { app_err("cp", sfull, " okunamadi", 0); rc = 1; continue; }
        if (cs.st_type == 2) {
            if (!o->recursive) { app_err("cp", sfull, " bir dizin (-r gerekli)", 0); rc = 1; continue; }
            if (copy_dir_to(sfull, dfull, o) != 0) rc = 1;
        } else {
            if (copy_file(sfull, dfull, o) != 0) rc = 1;
        }
    }
    (void)u_close((int)fd);
    if (rerr) { app_err("cp", src, " okunamadi", 0); rc = 1; }
    if (o->preserve && !o->no_clobber) (void)u_utime(dst, sst.st_mtime);
    return rc;
}
static int cp_link_dest(const char *dst, int kind, const char *target, const struct cp_opts *o) {
    struct stat dstst;
    int dexists = (u_stat(dst, &dstst) == 0);
    if (dexists) {
        if (o->no_clobber) return 0;
        if (dstst.st_type == 2) { app_err("cp", dst, " hedef bir dizin", 0); return 1; }
        if (o->interactive && !overwrite_ok(dst)) return 0;
        if (o->backup) {
            if (cp_backup(dst) != 0) return 1;
        } else if (u_fs_unlink(dst) != 0) {
            app_err("cp", dst, " kaldirilamadi", 0); return 1;
        }
    }
    long r = (kind == 2) ? u_symlink(target, dst) : u_link(target, dst);
    if (r != 0) {
        app_err("cp", dst, kind == 2 ? " sembolik bag olusturulamadi" : " sabit bag olusturulamadi", 0);
        return 1;
    }
    return 0;
}
static int cp_one(const char *src, const char *dst, const struct cp_opts *o) {
    struct stat sst, dstst;
    if (o->symlink) {
        if (u_stat(src, &sst) != 0) { app_err("cp", src, " okunamadi", 0); return 1; }
        return cp_link_dest(dst, 2, src, o);
    }
    if (o->hardlink) {
        if (u_stat(src, &sst) != 0) { app_err("cp", src, " okunamadi", 0); return 1; }
        if (sst.st_type == 2) { app_err("cp", src, " dizin sabit baglanamaz", 0); return 1; }
        return cp_link_dest(dst, 3, src, o);
    }
    char ltarget[160];
    long lrl = u_readlink(src, ltarget, sizeof(ltarget) - 1);
    if (lrl > 0 && o->no_deref) {
        ltarget[lrl] = 0;
        return cp_link_dest(dst, 2, ltarget, o);
    }
    if (u_stat(src, &sst) != 0) {
        app_err("cp", src, " okunamadi", 0);
        return 1;
    }
    int dexists = (u_stat(dst, &dstst) == 0);
    if (o->no_clobber && dexists) return 0;
    if (sst.st_type == 2) {
        if (!o->recursive) {
            app_err("cp", src, " bir dizin (-r gerekli)", 0);
            return 1;
        }
        if (dexists) {
            if (dstst.st_type != 2) {
                if (o->no_clobber) return 0;
                app_err("cp", dst, " hedef dizin degil", 0);
                return 1;
            }
            char inner[256];
            join_path(inner, sizeof(inner), dst, base_name(src));
            if (wu_eq(inner, src)) return 0;
            return copy_dir_to(src, inner, o);
        }
        return copy_dir_to(src, dst, o);
    }
    if (dexists && dstst.st_type == 2) {
        char inner[256];
        join_path(inner, sizeof(inner), dst, base_name(src));
        return copy_file(src, inner, o);
    }
    return copy_file(src, dst, o);
}
static int app_cp(int argc, char **argv) {
    struct cp_opts o;
    o.recursive = 0; o.interactive = 0; o.no_clobber = 0; o.update = 0;
    o.preserve = 0; o.hardlink = 0; o.symlink = 0; o.no_deref = 0; o.backup = 0;
    int first = 0;
    while (first < argc && argv[first][0] == '-' && argv[first][1]) {
        const char *a = argv[first];
        if (wu_eq(a, "--")) { first++; break; }
        if (wu_eq(a, "--preserve") || (a[0]=='-' && a[1]=='-' && a[2]=='p' && a[3]=='r' &&
            a[4]=='e' && a[5]=='s' && a[6]=='e' && a[7]=='r' && a[8]=='v' && a[9]=='e')) {
            o.preserve = 1; first++; continue;
        }
        for (int k = 1; a[k]; k++) {
            if (a[k] == 'r' || a[k] == 'R') o.recursive = 1;
            else if (a[k] == 'i') o.interactive = 1;
            else if (a[k] == 'f') o.interactive = 0;
            else if (a[k] == 'p') o.preserve = 1;
            else if (a[k] == 'a') { o.recursive = 1; o.preserve = 1; o.no_deref = 1; }
            else if (a[k] == 'n') o.no_clobber = 1;
            else if (a[k] == 'u') o.update = 1;
            else if (a[k] == 'b') o.backup = 1;
            else if (a[k] == 'l') o.hardlink = 1;
            else if (a[k] == 's') o.symlink = 1;
            else if (a[k] == 'd' || a[k] == 'P') o.no_deref = 1;
            else if (a[k] == 'L' || a[k] == 'H') o.no_deref = 0;
            else { app_err("cp", a, " desteklenmez", 0); return 2; }
        }
        first++;
    }
    int n = argc - first;
    if (n < 2) { usage_err("cp", "kullanim: cp [-r] [-p] [-a] [-i] [-n] [-u] [-b] [-l] [-s] <kaynak>... <hedef>"); return 2; }
    char **av = argv + first;
    char dstp[128];
    wu_resolve(av[n - 1], dstp, sizeof(dstp));
    struct stat dstst;
    int dstdir = (u_stat(dstp, &dstst) == 0 && dstst.st_type == 2);
    if (n > 2 && !dstdir) {
        app_err("cp", dstp, " hedef dizin degil", 0);
        return 1;
    }
    int rc = 0;
    for (int i = 0; i < n - 1; i++) {
        char srcp[128];
        wu_resolve(av[i], srcp, sizeof(srcp));
        if (n > 2) {
            char target[256];
            join_path(target, sizeof(target), dstp, base_name(srcp));
            if (cp_one(srcp, target, &o) != 0) rc = 1;
        } else {
            if (cp_one(srcp, dstp, &o) != 0) rc = 1;
        }
    }
    return rc;
}

static int mv_one(const char *srcarg, const char *dstarg, int interactive) {
    char src[128], dst[128], nsrc[256], ndst[256];
    wu_resolve(srcarg, src, sizeof(src));
    wu_resolve(dstarg, dst, sizeof(dst));
    struct stat sst, dstst;
    if (u_stat(src, &sst) != 0) { app_err("mv", src, " bulunamadi", 0); return 1; }
    int dexists = (u_stat(dst, &dstst) == 0);
    char target[128];
    if (dexists && dstst.st_type == 2) {
        join_path(target, sizeof(target), dst, base_name(src));
        dexists = (u_stat(target, &dstst) == 0);
    } else {
        wu_copy(target, sizeof(target), dst);
    }
    normalize_path(src, nsrc, sizeof(nsrc));
    normalize_path(target, ndst, sizeof(ndst));
    if (wu_eq(nsrc, ndst)) return 0;
    if (dexists) {
        if (interactive && !overwrite_ok(target)) return 0;
        if (dstst.st_type == 2 && sst.st_type != 2) {
            app_err("mv", target, " hedef bir dizin", 0);
            return 1;
        }
        if (dstst.st_type == 2 && sst.st_type == 2) {
            app_err("mv", target, " hedef dizin dolu/eslesme", 0);
            return 1;
        }
    }
    if (u_fs_rename(nsrc, ndst) == 0) return 0;
    /* rename desteklemeyen yollar icin kopyala+sil yedegi */
    if (sst.st_type == 2) {
        struct cp_opts co; co.recursive = 1; co.interactive = 0;
        co.no_clobber = 0; co.update = 0; co.preserve = 0;
        co.hardlink = 0; co.symlink = 0; co.no_deref = 0; co.backup = 0;
        if (copy_dir_to(nsrc, ndst, &co) != 0) return 1;
        if (rm_tree(nsrc, 1, 0, 0) != 0) return 1;
        return 0;
    }
    int n = read_all(nsrc, g_buf, (int)sizeof(g_buf));
    if (n < 0) { read_fail("mv", nsrc, n); return 1; }
    if (file_write(ndst, g_buf, n) != 0) {
        app_err("mv", ndst, " tasinamadi", 0);
        return 1;
    }
    if (u_fs_unlink(nsrc) != 0) {
        app_err("mv", nsrc, " silinemedi", 0);
        return 1;
    }
    return 0;
}
static int app_mv(int argc, char **argv) {
    int interactive = 0, first = 0;
    while (first < argc && argv[first][0] == '-' && argv[first][1]) {
        const char *a = argv[first];
        if (wu_eq(a, "--")) { first++; break; }
        for (int k = 1; a[k]; k++) {
            if (a[k] == 'i') interactive = 1;
            else if (a[k] == 'f') interactive = 0;
            else { app_err("mv", a, " desteklenmez", 0); return 2; }
        }
        first++;
    }
    int n = argc - first;
    if (n < 2) { usage_err("mv", "kullanim: mv [-i] [-f] <kaynak>... <hedef>"); return 2; }
    char **av = argv + first;
    char dpath[128];
    wu_resolve(av[n - 1], dpath, sizeof(dpath));
    struct stat dstst;
    int isdir = (u_stat(dpath, &dstst) == 0 && dstst.st_type == 2);
    if (n > 2 && !isdir) {
        app_err("mv", dpath, " hedef dizin degil", 0);
        return 1;
    }
    int rc = 0;
    for (int i = 0; i < n - 1; i++) {
        if (mv_one(av[i], av[n - 1], interactive) != 0) rc = 1;
    }
    return rc;
}

static int parse_count(const char *s, int *out) {
    if (!s || !s[0]) return -1;
    int v = 0;
    for (int i = 0; s[i]; i++) {
        if (s[i] < '0' || s[i] > '9') return -1;
        if (v > 1000000) return -1;
        v = v * 10 + (s[i] - '0');
    }
    *out = v;
    return 0;
}
struct hl_opts {
    int nlines, bytes, mode_set, quiet, verbose, follow, num_sign;
    char delim;
};
static int parse_count_signed(const char *s, int *out) {
    if (!s || !s[0]) return -1;
    int sign = 1, i = 0, v = 0;
    if (s[0] == '+' || s[0] == '-') { sign = (s[0] == '-') ? -1 : 1; i++; }
    if (!s[i]) return -1;
    for (; s[i]; i++) {
        if (s[i] < '0' || s[i] > '9') return -1;
        if (v > 1000000) return -1;
        v = v * 10 + (s[i] - '0');
    }
    *out = sign < 0 ? -v : v;
    return 0;
}
static int parse_hl_opts(int argc, char **argv, int *idx, struct hl_opts *o,
                         const char *app) {
    o->nlines = 10; o->bytes = 0; o->mode_set = 0; o->quiet = 0; o->verbose = 0;
    o->follow = 0; o->num_sign = 0; o->delim = '\n';
    int i = 0;
    while (i < argc) {
        const char *a = argv[i];
        if (a[0] != '-' || a[1] == 0) break;
        if (wu_eq(a, "--")) { i++; break; }
        if (wu_eq(a, "-q") || wu_eq(a, "--quiet")) { o->quiet = 1; i++; continue; }
        if (wu_eq(a, "-v") || wu_eq(a, "--verbose")) { o->verbose = 1; i++; continue; }
        if (wu_eq(a, "-z") || wu_eq(a, "--zero-terminated")) { o->delim = 0; i++; continue; }
        if (wu_eq(a, "-f") || wu_eq(a, "--follow") ||
            wu_eq(a, "--follow=name") || wu_eq(a, "--follow=descriptor")) {
            o->follow = 1; i++; continue;
        }
        if (wu_eq(a, "-s") || wu_eq(a, "--sleep-interval")) {
            if (i + 1 >= argc) { usage_err(app, "eksik aralik"); return -1; }
            char dummy[32];
            const char *sv = argv[i + 1];
            if (!sv[0] || u_strlen(sv) >= sizeof(dummy)) {
                usage_err(app, "gecersiz aralik"); return -1;
            }
            wu_copy(dummy, sizeof(dummy), sv);
            i += 2; continue;
        }
        if (wu_eq(a, "--pid")) {
            if (i + 1 >= argc) { usage_err(app, "eksik pid"); return -1; }
            i += 2; continue;
        }
        if (a[0]=='-' && a[1]=='-' && a[2]=='p' && a[3]=='i' && a[4]=='d' && a[5]=='=') {
            i++; continue;
        }
        if (a[0]=='-' && a[1]=='-' && a[2]=='s' && a[3]=='l' && a[4]=='e' &&
            a[5]=='e' && a[6]=='p' && a[7]=='-' && a[8]=='i' && a[9]=='n' &&
            a[10]=='t' && a[11]=='e' && a[12]=='r' && a[13]=='v' && a[14]=='a' &&
            a[15]=='l' && a[16]=='=') { i++; continue; }
        if (wu_eq(a, "-n") || wu_eq(a, "-c")) {
            if (i + 1 >= argc) { usage_err(app, "eksik sayi"); return -1; }
            const char *sv = argv[i + 1];
            int v = 0;
            if (parse_count_signed(sv, &v) != 0) {
                usage_err(app, "gecersiz sayi"); return -1;
            }
            o->num_sign = (sv[0] == '-') ? -1 : ((sv[0] == '+') ? 1 : 0);
            if (v < 0) v = -v;
            if (a[1] == 'n') { o->nlines = v; o->bytes = 0; }
            else { o->bytes = v; o->nlines = 0; }
            o->mode_set = (a[1] == 'n') ? 1 : 2;
            i += 2; continue;
        }
        if (a[0] == '-' && (a[1] == 'n' || a[1] == 'c') && a[2]) {
            const char *sv = a + 2;
            int v = 0;
            if (parse_count_signed(sv, &v) != 0) {
                usage_err(app, "gecersiz sayi"); return -1;
            }
            o->num_sign = (sv[0] == '-') ? -1 : ((sv[0] == '+') ? 1 : 0);
            if (v < 0) v = -v;
            if (a[1] == 'n') { o->nlines = v; o->bytes = 0; o->mode_set = 1; }
            else { o->bytes = v; o->nlines = 0; o->mode_set = 2; }
            i++; continue;
        }
        /* GNU kisayol: head -5 / tail -5 (satir sayisi) */
        if (a[0] == '-' && a[1] >= '0' && a[1] <= '9') {
            int v = 0;
            if (parse_count_signed(a + 1, &v) != 0 || v < 0) {
                usage_err(app, "gecersiz sayi"); return -1;
            }
            o->nlines = v; o->bytes = 0; o->mode_set = 1; o->num_sign = 0;
            i++; continue;
        }
        app_err(app, a, " desteklenmez", 0);
        return -1;
    }
    *idx = i;
    return 0;
}
static void hl_header(const char *name, int *any_hdr) {
    if (*any_hdr) out_nl();
    out_s("==> "); out_s(name); out_s(" <==\n");
    *any_hdr = 1;
}
/* --follow: mevcut dosyayi ilk bolum yazildiktan sonra izler; ayni ms'de
 * birden cok yazim olabilecegi icin 20ms'lik yoklamayla buyume/truncate
 * izler. SIGKILL/SIGINT ile sonlanana kadar calisir (GNU semantigine yakin). */
static int follow_loop(const char *path, int offset, int rc0) {
    (void)rc0;
    for (;;) {
        u_sleep_ms(20);
        struct stat st;
        if (u_stat(path, &st) != 0 || st.st_type == 2) continue;
        int size = (int)st.st_size;
        if (size > 65536) size = 65536;
        if (size < offset) offset = 0;
        if (size > offset) {
            long fd = u_open(path, O_RDONLY);
            if (fd < 0) continue;
            char buf[512];
            (void)u_lseek((int)fd, offset, 0);
            long r = u_read_fd((int)fd, buf, sizeof(buf));
            (void)u_close((int)fd);
            if (r > 0) {
                if (write_all(1, buf, (int)r) != 0) return 1;
                offset += (int)r;
            }
        }
    }
}
static int app_head(int argc, char **argv) {
    int idx = 0;
    struct hl_opts o;
    if (parse_hl_opts(argc, argv, &idx, &o, "head") < 0) return 2;
    if (idx >= argc) { usage_err("head", "eksik dosya"); return 2; }
    int nfiles = argc - idx, rc = 0, any_hdr = 0;
    int hdr_enabled = o.verbose || (!o.quiet && nfiles > 1);
    for (int fi = idx; fi < argc; fi++) {
        const char *arg = argv[fi];
        char path[128];
        wu_resolve(arg, path, sizeof(path));
        if (hdr_enabled) hl_header(arg, &any_hdr);
        int n = read_all(path, g_buf, (int)sizeof(g_buf));
        if (n < 0) { read_fail("head", path, n); rc = 1; continue; }
        int end = 0;
        if (o.mode_set == 2) {
            if (o.num_sign < 0) end = (n > o.bytes) ? (n - o.bytes) : 0;
            else end = n < o.bytes ? n : o.bytes;
        } else if (o.num_sign < 0) {
            int total = 0;
            for (int i = 0; i < n; i++) if (g_buf[i] == o.delim) total++;
            if (n > 0 && g_buf[n - 1] != o.delim) total++;
            int keep = total > o.nlines ? total - o.nlines : 0;
            int lines = 0;
            while (end < n && lines < keep) {
                if (g_buf[end] == o.delim) lines++;
                end++;
            }
        } else {
            int lines = 0;
            while (end < n && lines < o.nlines) {
                if (g_buf[end] == o.delim) lines++;
                end++;
            }
        }
        if (end > 0 && write_all(1, g_buf, end) != 0) {
            app_err("head", "yazilamadi", 0, 0);
            return 1;
        }
        if (o.follow) return follow_loop(path, n, rc);
    }
    return rc;
}

static int app_tail(int argc, char **argv) {
    int idx = 0;
    struct hl_opts o;
    if (parse_hl_opts(argc, argv, &idx, &o, "tail") < 0) return 2;
    if (idx >= argc) { usage_err("tail", "eksik dosya"); return 2; }
    int nfiles = argc - idx, rc = 0, any_hdr = 0;
    int hdr_enabled = o.verbose || (!o.quiet && nfiles > 1);
    for (int fi = idx; fi < argc; fi++) {
        const char *arg = argv[fi];
        char path[128];
        wu_resolve(arg, path, sizeof(path));
        if (hdr_enabled) hl_header(arg, &any_hdr);
        int n = read_all(path, g_buf, (int)sizeof(g_buf));
        if (n < 0) { read_fail("tail", path, n); rc = 1; continue; }
        int start = n;
        if (o.mode_set == 2) {
            if (o.num_sign > 0) {
                int k = o.bytes > 0 ? o.bytes - 1 : 0;
                start = (k < n) ? k : n;
            } else {
                start = (n > o.bytes) ? (n - o.bytes) : 0;
            }
        } else if (o.num_sign > 0) {
            if (o.nlines <= 1) start = 0;
            else {
                int need = o.nlines - 1, seen = 0, i = 0;
                for (; i < n; i++) {
                    if (g_buf[i] == o.delim) {
                        if (++seen == need) { start = i + 1; break; }
                    }
                }
                if (seen < need) start = n;
            }
        } else if (o.nlines > 0) {
            int i = n - 1;
            if (i >= 0 && g_buf[i] == o.delim) i--;
            int lines = 0;
            while (i >= 0) {
                if (g_buf[i] == o.delim) {
                    lines++;
                    if (lines == o.nlines) { start = i + 1; goto done; }
                }
                i--;
            }
            start = 0;
        } else {
            start = n;
        }
done:
        if (start < 0) start = 0;
        if (n - start > 0 && write_all(1, g_buf + start, n - start) != 0) {
            app_err("tail", "yazilamadi", 0, 0);
            return 1;
        }
        if (o.follow) return follow_loop(path, n, rc);
    }
    return rc;
}

static int name_match(const char *pat, const char *name) {
    int pi = 0, ni = 0, star = -1, mark = 0;
    while (name[ni]) {
        if (pat[pi] == '*') { star = pi++; mark = ni; }
        else if (pat[pi] == '?' || pat[pi] == name[ni]) { pi++; ni++; }
        else if (star >= 0) { pi = star + 1; ni = ++mark; }
        else return 0;
    }
    while (pat[pi] == '*') pi++;
    return pat[pi] == 0;
}
/* Sadelestirilmis tam-yol regex: ^ $ . * + ? \x [abc]/[a-z] destegi. */
static int rx_class(const char **pp, char c) {
    const char *p = *pp + 1;
    int neg = 0, hit = 0;
    if (*p == '!') { neg = 1; p++; }
    while (*p && *p != ']') {
        char lo = *p++;
        if (*p == '-' && p[1] && p[1] != ']') {
            p++;
            char hi = *p++;
            if ((unsigned char)c >= (unsigned char)lo && (unsigned char)c <= (unsigned char)hi) hit = 1;
        } else if (lo == c) hit = 1;
    }
    if (*p == ']') p++;
    *pp = p;
    return neg ? !hit : hit;
}
static int rx_here(const char *p, const char *s);
static int rx_repeat(const char *p, const char *atom, const char *s);
static int rx_atom(const char *atom, char c) {
    if (atom[0] == '.') return c != 0;
    if (atom[0] == '[') { const char *q = atom; return rx_class(&q, c); }
    if (atom[0] == '\\' && atom[1]) return c == atom[1];
    return c == atom[0];
}
static int rx_repeat(const char *p, const char *atom, const char *s) {
    (void)atom;
    return rx_here(p, s);
}
static int rx_here(const char *p, const char *s) {
    if (!*p) return !*s;
    if (*p == '$' && !p[1]) return !*s;
    char atom[8]; int an = 0;
    if (*p == '\\' && p[1] && an < 7) { atom[an++] = *p++; atom[an++] = *p++; }
    else if (*p == '[') {
        atom[an++] = *p++;
        if (*p == '!' || *p == '^') atom[an++] = *p++;
        if (an < 7 && *p == ']') atom[an++] = *p++;
        while (*p && *p != ']' && an < 7) atom[an++] = *p++;
        if (*p == ']' && an < 7) atom[an++] = *p++;
    } else if (an < 7) atom[an++] = *p++;
    atom[an] = 0;
    char quant = 0;
    if (*p == '*' || *p == '+' || *p == '?') quant = *p++;
    int match1 = *s && rx_atom(atom, *s);
    if (quant == '*') {
        if (rx_repeat(p, atom, s)) return 1;
        while (*s && rx_atom(atom, *s)) { s++; if (rx_repeat(p, atom, s)) return 1; }
        return 0;
    }
    if (quant == '+') {
        if (!match1) return 0;
        s++;
        if (rx_repeat(p, atom, s)) return 1;
        while (*s && rx_atom(atom, *s)) { s++; if (rx_repeat(p, atom, s)) return 1; }
        return 0;
    }
    if (quant == '?') {
        if (match1 && rx_here(p, s + 1)) return 1;
        return rx_here(p, s);
    }
    if (!match1) return 0;
    return rx_here(p, s + 1);
}
static int regex_match(const char *pat, const char *s) {
    if (pat[0] == '^') return rx_here(pat + 1, s);
    for (;; s++) {
        if (rx_here(pat, s)) return 1;
        if (!*s) return 0;
    }
}
static const char *find_base(const char *path) {
    if (!path) return "";
    const char *b = path;
    for (const char *p = path; *p; p++) if (*p == '/') b = p + 1;
    if (!(b[0] == 0 && path[0] == '/')) return b;
    return "/";
}
static int find_match(const char *path, const char *namepat, char type,
                      int *is_dir_out) {
    struct stat st;
    int is_dir = (u_stat(path, &st) == 0 && st.st_type == 2);
    if (is_dir_out) *is_dir_out = is_dir;
    if (type == 'f' && is_dir) return 0;
    if (type == 'd' && !is_dir) return 0;
    if (namepat && !name_match(namepat, find_base(path))) return 0;
    return 1;
}
struct find_opts {
    const char *namepat;
    const char *regexpat;
    char type;
    int maxdepth, have_max;
    int nroots;
    const char *roots[8];
    int nexec;
    char exec_args[2][12][128];
    int exec_nargs[2];
    int print0, do_print, do_delete;
    const char *printf_fmt;
    const char *fprint_path;
    int fprint_started;
};
static struct find_opts g_find;
static int subst_braces(const char *in, const char *path, char *out, int cap) {
    int o = 0;
    for (int i = 0; in[i]; ) {
        if (in[i] == '{' && in[i + 1] == '}') {
            for (int k = 0; path[k]; k++) {
                if (o >= cap - 1) return -1;
                out[o++] = path[k];
            }
            i += 2;
        } else {
            if (o >= cap - 1) return -1;
            out[o++] = in[i++];
        }
    }
    out[o] = 0;
    return 0;
}
static int append_arg(char *line, int *o, int cap, const char *s) {
    if (*o > 0) { if (*o >= cap - 1) return -1; line[(*o)++] = ' '; }
    for (int i = 0; s && s[i]; i++) {
        if (*o >= cap - 1) return -1;
        line[(*o)++] = s[i];
    }
    line[*o] = 0;
    return 0;
}
static int find_run_exec(const char *path) {
    for (int e = 0; e < g_find.nexec; e++) {
        if (g_find.exec_nargs[e] <= 0) continue;
        const char *cmd = g_find.exec_args[e][0];
        char prog[80];
        int has_slash = 0;
        for (int i = 0; cmd[i]; i++) if (cmd[i] == '/') { has_slash = 1; break; }
        if (has_slash) {
            int o = 0;
            for (int i = 0; cmd[i] && o < 79; i++) prog[o++] = cmd[i];
            prog[o] = 0;
        } else {
            int o = 0;
            const char *pre = "/bin/";
            for (int i = 0; pre[i] && o < 78; i++) prog[o++] = pre[i];
            for (int i = 0; cmd[i] && o < 79; i++) prog[o++] = cmd[i];
            prog[o] = 0;
        }
        char line[240]; int lo = 0; line[0] = 0;
        if (append_arg(line, &lo, sizeof(line), cmd) < 0) return -1;
        for (int a = 1; a < g_find.exec_nargs[e]; a++) {
            char sub[128];
            if (subst_braces(g_find.exec_args[e][a], path, sub, sizeof(sub)) < 0) return -1;
            if (append_arg(line, &lo, sizeof(line), sub) < 0) return -1;
        }
        long pid = u_spawn_child(prog, line);
        if (pid < 0) return -1;
        int st = 0;
        long r;
        while ((r = u_waitpid(pid, &st, 0)) == 0) u_sleep_ms(1);
        if (r < 0) return -1;
    }
    return 0;
}
static void out_dec_u(u64 v) {
    char b[24]; int n = 0;
    if (v == 0) b[n++] = '0';
    while (v > 0 && n < 24) { b[n++] = (char)('0' + (v % 10)); v /= 10; }
    while (n > 0) out_c(b[--n]);
}
static void out_oct_u(u32 v) {
    char b[16]; int n = 0;
    if (v == 0) b[n++] = '0';
    while (v > 0 && n < 16) { b[n++] = (char)('0' + (v & 7u)); v >>= 3; }
    while (n > 0) out_c(b[--n]);
}
static void find_printf_one(const char *fmt, const char *path, int depth,
                            const struct stat *st, int have_st, int is_dir) {
    for (int i = 0; fmt[i]; i++) {
        if (fmt[i] == '\\') {
            i++;
            if (fmt[i] == 'n') out_c('\n');
            else if (fmt[i] == 't') out_c('\t');
            else if (fmt[i] == '0') out_c(0);
            else if (fmt[i] == '\\') out_c('\\');
            else if (fmt[i]) out_c(fmt[i]);
        } else if (fmt[i] == '%' && fmt[i + 1]) {
            i++;
            char c = fmt[i];
            if (c == '%') out_c('%');
            else if (c == 'p') out_s(path);
            else if (c == 'f') out_s(find_base(path));
            else if (c == 'h') {
                const char *b = find_base(path);
                int n = (int)(b - path);
                if (n <= 0) out_c('/');
                else {
                    if (n > 1 && path[n - 1] == '/') n--;
                    for (int k = 0; k < n; k++) out_c(path[k]);
                }
            } else if (c == 's') out_dec_u(have_st ? st->st_size : 0);
            else if (c == 'm') out_oct_u(have_st ? (st->st_mode & 0777u) : 0);
            else if (c == 'd') out_dec_u((u64)depth);
            else if (c == 'y') {
                if (!have_st) out_c('?');
                else if (st->st_type == 3) out_c('l');
                else if (is_dir) out_c('d');
                else out_c('f');
            } else if (c == 'T' && fmt[i + 1] == '@') {
                i++;
                out_dec_u(have_st ? st->st_mtime : 0);
            } else { out_c('%'); out_c(c); }
        } else out_c(fmt[i]);
    }
}
static int find_fprint(const char *path) {
    char fp[128];
    wu_resolve(g_find.fprint_path, fp, sizeof(fp));
    int fl = g_find.fprint_started ? (O_WRONLY | O_CREAT | O_APPEND)
                                   : (O_WRONLY | O_CREAT | O_TRUNC);
    long fd = u_open(fp, fl);
    if (fd < 0) { app_err("find", fp, " yazilamadi", 0); return -1; }
    g_find.fprint_started = 1;
    int rc = 0;
    if (write_all((int)fd, path, (int)u_strlen(path)) != 0) rc = -1;
    if (rc == 0 && write_all((int)fd, "\n", 1) != 0) rc = -1;
    (void)u_close((int)fd);
    if (rc != 0) app_err("find", fp, " yazilamadi", 0);
    return rc;
}
static int find_walk(const char *path, int depth, const struct find_opts *o,
                     int *truncated, int *exec_err) {
    struct stat st;
    int okst = (u_stat(path, &st) == 0);
    if (!okst && depth == 0) return -1;
    int is_dir = okst && st.st_type == 2;
    int match = 1;
    if (o->type == 'f' && is_dir) match = 0;
    if (o->type == 'd' && !is_dir) match = 0;
    if (o->namepat && !name_match(o->namepat, find_base(path))) match = 0;
    if (o->regexpat && !regex_match(o->regexpat, path)) match = 0;
    int has_action = o->nexec > 0 || o->print0 || o->do_print || o->do_delete ||
                     o->printf_fmt || o->fprint_path;
    int rc = 0;
    if (!o->do_delete) {
        if (match) {
            if (o->nexec > 0) {
                if (find_run_exec(path) != 0) *exec_err = 1;
            }
            if (o->printf_fmt)
                find_printf_one(o->printf_fmt, path, depth, &st, okst, is_dir);
            if (o->print0) { out_s(path); out_c(0); }
            if (o->do_print) { out_s(path); out_nl(); }
            if (o->fprint_path && find_fprint(path) != 0) *exec_err = 1;
            if (!has_action) { out_s(path); out_nl(); }
        }
    }
    if (!is_dir) {
        if (o->do_delete && match && u_fs_unlink(path) != 0) {
            app_err("find", path, " silinemedi", 0);
            return 1;
        }
        return rc;
    }
    int descend = 1;
    if (o->have_max && depth >= o->maxdepth) descend = 0;
    else if (!o->have_max && depth >= 8) {
        if (truncated) *truncated = 1;
        descend = 0;
    }
    if (descend) {
        long fd = u_open(path, O_RDONLY | O_DIRECTORY);
        if (fd < 0) return -1;
        char name[128];
        for (;;) {
            long r = u_readdir((int)fd, name, sizeof(name) - 1);
            if (r == 0) break;
            if (r < 0) { rc = -1; break; }
            name[r] = 0;
            if (wu_eq(name, ".") || wu_eq(name, "..")) continue;
            char full[256];
            join_path(full, sizeof(full), path, name);
            if (find_walk(full, depth + 1, o, truncated, exec_err) != 0) rc = -1;
        }
        (void)u_close((int)fd);
    }
    if (o->do_delete && match) {
        if (u_fs_rmdir(path) != 0) {
            app_err("find", path, " silinemedi", 0);
            rc = 1;
        }
    }
    return rc;
}
static int app_find(int argc, char **argv) {
    struct find_opts *o = &g_find;
    o->namepat = 0; o->regexpat = 0; o->type = 0; o->maxdepth = 8; o->have_max = 0;
    o->nroots = 0; o->nexec = 0; o->print0 = 0; o->do_print = 0; o->do_delete = 0;
    o->printf_fmt = 0; o->fprint_path = 0; o->fprint_started = 0;
    int i = 0;
    while (i < argc) {
        const char *a = argv[i];
        if (wu_eq(a, "-L") || wu_eq(a, "-H") || wu_eq(a, "-P")) { i++; continue; }
        if (a[0] == '-' && a[1]) break;
        if (o->nroots >= 8) { app_err("find", a, " fazla kok", 0); return 2; }
        o->roots[o->nroots++] = a;
        i++;
    }
    if (o->nroots == 0) o->roots[o->nroots++] = ".";
    while (i < argc) {
        const char *a = argv[i];
        if (wu_eq(a, "-L") || wu_eq(a, "-H") || wu_eq(a, "-P")) { i++; continue; }
        if (wu_eq(a, "-name")) {
            if (i + 1 >= argc) { usage_err("find", "eksik desen"); return 2; }
            o->namepat = argv[++i];
        } else if (wu_eq(a, "-regex")) {
            if (i + 1 >= argc) { usage_err("find", "eksik desen"); return 2; }
            o->regexpat = argv[++i];
        } else if (wu_eq(a, "-print0")) {
            o->print0 = 1;
        } else if (wu_eq(a, "-print")) {
            o->do_print = 1;
        } else if (wu_eq(a, "-printf")) {
            if (i + 1 >= argc) { usage_err("find", "eksik printf bicimi"); return 2; }
            o->printf_fmt = argv[++i];
        } else if (wu_eq(a, "-fprint")) {
            if (i + 1 >= argc) { usage_err("find", "eksik fprint dosyasi"); return 2; }
            o->fprint_path = argv[++i];
        } else if (wu_eq(a, "-delete")) {
            o->do_delete = 1;
        } else if (wu_eq(a, "-type")) {
            if (i + 1 >= argc) { usage_err("find", "eksik tur"); return 2; }
            const char *t = argv[++i];
            if (!wu_eq(t, "f") && !wu_eq(t, "d")) { usage_err("find", "gecersiz tur"); return 2; }
            o->type = t[0];
        } else if (wu_eq(a, "-maxdepth")) {
            if (i + 1 >= argc) { usage_err("find", "eksik derinlik"); return 2; }
            int v = 0;
            if (parse_count(argv[++i], &v) != 0 || v < 0 || v > 8) {
                usage_err("find", "gecersiz derinlik (0..8)"); return 2;
            }
            o->maxdepth = v; o->have_max = 1;
        } else if (wu_eq(a, "-exec")) {
            if (o->nexec >= 2) { usage_err("find", "en fazla 2 -exec"); return 2; }
            int e = o->nexec, n = 0;
            i++;
            while (i < argc && !wu_eq(argv[i], ";") && !wu_eq(argv[i], "+")) {
                if (n >= 12) { usage_err("find", "-exec arguman siniri"); return 2; }
                int len = 0;
                const char *src = argv[i];
                while (src[len] && len < 127) { o->exec_args[e][n][len] = src[len]; len++; }
                if (src[len]) { usage_err("find", "-exec argumani cok uzun"); return 2; }
                o->exec_args[e][n][len] = 0;
                n++; i++;
            }
            if (i >= argc) { usage_err("find", "-exec icin ';' veya '+' gerekli"); return 2; }
            i++; /* ';' veya '+' (basit esdeger: her eslesme icin calistir) */
            if (n <= 0) { usage_err("find", "-exec komutu eksik"); return 2; }
            o->exec_nargs[e] = n;
            o->nexec++;
            continue;
        } else if (a[0] == '-' && a[1]) {
            app_err("find", a, " desteklenmez", 0);
            return 2;
        } else {
            app_err("find", a, " fazla arguman", 0);
            return 2;
        }
        i++;
    }
    int rc = 0, truncated = 0, exec_err = 0;
    for (int r = 0; r < o->nroots; r++) {
        char path[128];
        wu_resolve(o->roots[r], path, sizeof(path));
        if (find_walk(path, 0, o, &truncated, &exec_err) != 0) {
            app_err("find", path, " acilamadi", 0);
            rc = 1;
        }
    }
    if (truncated)
        app_err("find", o->roots[0], " derinlik siniri 8: alt dizinler atlandi", 0);
    if (exec_err) rc = 1;
    return rc;
}

static int app_readlink(int argc, char **argv) {
    if (argc < 1) { usage_err("readlink", "eksik yol"); return 2; }
    if (argc > 1) { usage_err("readlink", "fazla arguman"); return 2; }
    char path[128], buf[160];
    wu_resolve(argv[0], path, sizeof(path));
    long n = u_readlink(path, buf, sizeof(buf) - 1);
    if (n < 0) { app_err("readlink", path, " sembolik bag degil", 0); return 1; }
    buf[n] = 0;
    out_s(buf);
    out_nl();
    return 0;
}
static int app_ln(int argc, char **argv) {
    int sym = 0, force = 0, first = 0;
    while (first < argc && argv[first][0] == '-' && argv[first][1]) {
        const char *a = argv[first];
        for (int k = 1; a[k]; k++) {
            if (a[k] == 's') sym = 1;
            else if (a[k] == 'f') force = 1;
            else { app_err("ln", a, " desteklenmez", 0); return 2; }
        }
        first++;
    }
    if (argc - first < 2) { usage_err("ln", "kullanim: ln [-sf] <hedef> <bag>"); return 2; }
    char target[128], linkp[128];
    wu_resolve(argv[first], target, sizeof(target));
    wu_resolve(argv[first + 1], linkp, sizeof(linkp));
    struct stat st;
    if (u_stat(linkp, &st) == 0) {
        if (!force) { app_err("ln", linkp, " zaten var", 0); return 1; }
        if (u_fs_unlink(linkp) != 0) { app_err("ln", linkp, " kaldirilamadi", 0); return 1; }
    }
    long r = sym ? u_symlink(target, linkp) : u_link(target, linkp);
    if (r != 0) { app_err("ln", linkp, sym ? " sembolik bag olusturulamadi" : " sabit bag olusturulamadi", 0); return 1; }
    return 0;
}
static int app_pwd(int argc, char **argv) {
    (void)argc; (void)argv;
    char cwd[128];
    long r = u_getcwd(cwd, sizeof(cwd));
    if (r <= 0) { app_err("pwd", "gecersiz calisma dizini", 0, 0); return 1; }
    cwd[sizeof(cwd) - 1] = 0;
    out_s(cwd);
    out_nl();
    return 0;
}

static int app_uname(int argc, char **argv) {
    (void)argc; (void)argv;
    out_s("charOS 64-bit\n");
    return 0;
}

static int app_basename(int argc, char **argv) {
    if (argc < 1) { usage_err("basename", "eksik yol"); return 2; }
    const char *p = argv[0];
    if (!p[0]) { app_err("basename", "gecersiz yol", 0, 0); return 1; }
    int len = (int)u_strlen(p);
    while (len > 1 && p[len - 1] == '/') len--;
    if (len == 1 && p[0] == '/') { out_s("/"); out_nl(); return 0; }
    int start = 0;
    for (int i = 0; i < len; i++) if (p[i] == '/') start = i + 1;
    for (int i = start; i < len; i++) out_c(p[i]);
    out_nl();
    return 0;
}

static int app_dirname(int argc, char **argv) {
    if (argc < 1) { usage_err("dirname", "eksik yol"); return 2; }
    const char *p = argv[0];
    int len = (int)u_strlen(p);
    if (len == 0) { app_err("dirname", "gecersiz yol", 0, 0); return 1; }
    while (len > 1 && p[len - 1] == '/') len--;
    int last = -1;
    for (int i = 0; i < len; i++) if (p[i] == '/') last = i;
    if (last < 0) { out_s(".\n"); return 0; }
    int end = last;
    while (end > 1 && p[end - 1] == '/') end--;
    if (end == 0) { out_s("/\n"); return 0; }
    for (int i = 0; i < end; i++) out_c(p[i]);
    out_nl();
    return 0;
}

static int app_true(int argc, char **argv) { (void)argc; (void)argv; return 0; }
static int app_false(int argc, char **argv) { (void)argc; (void)argv; return 1; }

void _start(void) __attribute__((section(".text.start")));
void _start(void) {
    char args[512];
    char *argv[64];
    wu_copy_args(args, sizeof(args));
    int argc = wu_split(args, argv, 64);
    if (argc <= 0) {
        err_s("wbox64: applet belirtilmedi\n");
        u_exit(2);
    }
    const char *a0 = base_name(argv[0]);
    const char *app;
    int first;
    if (wu_eq(a0, "wbox64") || wu_eq(a0, "box") || wu_eq(a0, "wbox64dyn") || wu_eq(a0, "wbox64dyn.elf")) {
        if (argc < 2) {
            err_s("wbox64: applet belirtilmedi\n");
            u_exit(2);
        }
        app = argv[1];
        first = 2;
    } else {
        app = a0;
        first = 1;
    }
    int nargs = argc - first;
    char **av = argv + first;
    int rc;
    if (wu_eq(app, "mkdir")) rc = app_mkdir(nargs, av);
    else if (wu_eq(app, "rmdir")) rc = app_rmdir(nargs, av);
    else if (wu_eq(app, "rm")) rc = app_rm(nargs, av);
    else if (wu_eq(app, "touch")) rc = app_touch(nargs, av);
    else if (wu_eq(app, "head")) rc = app_head(nargs, av);
    else if (wu_eq(app, "tail")) rc = app_tail(nargs, av);
    else if (wu_eq(app, "link") || wu_eq(app, "ln")) rc = app_ln(nargs, av);
    else if (wu_eq(app, "readlink")) rc = app_readlink(nargs, av);
    else if (wu_eq(app, "cp")) rc = app_cp(nargs, av);
    else if (wu_eq(app, "mv")) rc = app_mv(nargs, av);
    else if (wu_eq(app, "find")) rc = app_find(nargs, av);
    else if (wu_eq(app, "pwd")) rc = app_pwd(nargs, av);
    else if (wu_eq(app, "uname")) rc = app_uname(nargs, av);
    else if (wu_eq(app, "basename")) rc = app_basename(nargs, av);
    else if (wu_eq(app, "dirname")) rc = app_dirname(nargs, av);
    else if (wu_eq(app, "true")) rc = app_true(nargs, av);
    else if (wu_eq(app, "false")) rc = app_false(nargs, av);
    else {
        app_err(app, "bilinmeyen applet", 0, 0);
        rc = 2;
    }
    if (g_out_fail && rc == 0) rc = 1;
    u_exit(rc);
}

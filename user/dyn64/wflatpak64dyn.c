/* Faz 4.3: Flatpak benzeri yerel uygulama yoneticisi (cevrimdisi bundle).
 * Komutlar: init, remote-add, remotes, build, install, list, run, update,
 * uninstall, info. Sandbox ilkesi SYS_SANDBOX ile cekirdekte uygulanir. */
#include "user64/flat64.h"
#include "user64/seccomp64.h"
#include "user64/https64.h"
#include "user64/mountns64.h"

#define FP_ROOT "/var/lib/flatpak"
#define FP_APP  "/var/lib/flatpak/app"
#define FP_REPO "/var/lib/flatpak/repo"
#define FP_RT   "/var/lib/flatpak/runtime"

static void usage(void) {
    printf("kullanim: wflatpak init | remote-add <ad> <url> | remotes\n"
           "  build <id> <surum> <giris> <cikti> <dosya>\n"
           "  install [--allow-unsigned] <bundle.flatpak|https://...>\n"
           "  list | run <id> [-- arg...] | update <...> | uninstall <id> | info <id>\n");
}
static void path_join(char *out, u32 cap, const char *a, const char *b) {
    u32 o = 0;
    for (u32 i = 0; a[i] && o + 1 < cap; i++) out[o++] = a[i];
    if (o > 0 && out[o-1] != '/' && o + 1 < cap) out[o++] = '/';
    for (u32 i = 0; b[i] && o + 1 < cap; i++) out[o++] = b[i];
    out[o] = 0;
}
static int ensure_dirs(void) {
    if (flat_mkdir_p(FP_ROOT) != 0) return -1;
    if (flat_mkdir_p(FP_APP) != 0) return -1;
    if (flat_mkdir_p(FP_RT) != 0) return -1;
    if (flat_repo_init(FP_REPO) != 0) return -1;
    return 0;
}
static int ensure_runtime(void) {
    char meta[80];
    path_join(meta, sizeof(meta), FP_RT, "meta");
    char id[64] = "org.freedesktop.Platform", ver[16] = "23.08";
    /* Imajla gelen runtime tanimi /boot/apps/platform.flatpak icindedir. */
    static u8 raw[8192];
    u32 n = 0;
    if (flat_read_file("/boot/apps/platform.flatpak", raw, sizeof(raw), &n) == 0) {
        struct flat_bundle b;
        if (flat_bundle_parse(raw, n, &b) == 0) {
            u32 l = (u32)strlen(b.id); if (l > 63) l = 63;
            for (u32 i = 0; i < l; i++) id[i] = b.id[i];
            id[l] = 0;
            l = (u32)strlen(b.version); if (l > 15) l = 15;
            for (u32 i = 0; i < l; i++) ver[i] = b.version[i];
            ver[l] = 0;
        }
    }
    if (flat_meta_write(meta, id, ver, "runtime",
                        "org.freedesktop.Platform/x86_64/23.08",
                        "embedded-charos64-runtime") != 0) return -1;
    char hex[65];
    char txt[128];
    snprintf(txt, sizeof(txt), "runtime %s %s", id, ver);
    if (flat_repo_store(FP_REPO, "runtime/org.freedesktop.Platform/x86_64/23.08",
                        (const u8 *)txt, (u32)strlen(txt), hex) != 0) return -1;
    return 0;
}
static int app_paths(const char *id, char appdir[80], char filesdir[80],
                     char metapath[96], char filepath[128]) {
    char key[9];
    flat_id_key(id, key);
    path_join(appdir, 80, FP_APP, key);
    path_join(filesdir, 80, appdir, "files");
    path_join(metapath, 96, appdir, "meta");
    if (filepath) filepath[0] = 0;
    return 0;
}
static u8 fp_raw[70000];
static int install_mem(const u8 *raw, u32 n, int updating, int allow_unsigned,
                       const char *src) {
    struct flat_bundle b;
    if (flat_bundle_parse(raw, n, &b) != 0) {
        printf("[FLATPAK] FAIL gecersiz bundle %s\n", src); return -1;
    }
    int signed_ok = 0;
    if (b.flags & FLAT_BUNDLE_FLAG_SIGNED) {
        if (flat_bundle_verify_signature(&b) != 0) {
            printf("[FLATPAK] FAIL imza dogrulanamadi %s\n", src); return -1;
        }
        signed_ok = 1;
    } else if (!allow_unsigned) {
        printf("[FLATPAK] FAIL imzasiz bundle reddedildi %s\n", src); return -1;
    }
    if (ensure_dirs() != 0 || ensure_runtime() != 0) {
        printf("[FLATPAK] FAIL depo/runtime hazirlanamadi\n"); return -1;
    }
    /* tum dosyalarin SHA-256'sini dogrula */
    for (u32 k = 0; k < b.nfiles; k++) {
        u8 d[32];
        flat_sha256(raw + b.files[k].off, b.files[k].size, d);
        if (memcmp(d, b.files[k].sha, 32) != 0) {
            printf("[FLATPAK] FAIL checksum %s\n", b.files[k].path); return -1;
        }
    }
    char appdir[80], filesdir[80], metapath[96], filepath[128], ref[80];
    app_paths(b.id, appdir, filesdir, metapath, filepath);
    if (flat_mkdir_p(appdir) != 0 || flat_mkdir_p(filesdir) != 0) {
        printf("[FLATPAK] FAIL uygulama dizini id=%s\n", b.id); return -1;
    }
    char first_hex[65] = "";
    for (u32 k = 0; k < b.nfiles; k++) {
        const u8 *data = raw + b.files[k].off;
        u32 sz = (u32)b.files[k].size;
        snprintf(ref, sizeof(ref), "%s/%s", b.id, b.files[k].path);
        char hex[65];
        if (flat_repo_store(FP_REPO, ref, data, sz, hex) != 0) {
            printf("[FLATPAK] FAIL repo store %s\n", ref); return -1;
        }
        if (k == 0) { for (int i = 0; i < 65; i++) first_hex[i] = hex[i]; }
        path_join(filepath, sizeof(filepath), filesdir, b.files[k].path);
        if (flat_write_file(filepath, data, sz) != 0) {
            printf("[FLATPAK] FAIL yazma %s\n", filepath); return -1;
        }
        chmod(filepath, 0755);
    }
    if (flat_meta_write(metapath, b.id, b.version, b.entry, b.runtime, first_hex) != 0) {
        printf("[FLATPAK] FAIL meta yazma id=%s\n", b.id); return -1;
    }
    char sigalg[24] = "unsigned";
    if (signed_ok && flat_key_alg(b.key_id, sigalg, sizeof(sigalg)) != 0)
        snprintf(sigalg, sizeof(sigalg), "signed");
    printf("[FLATPAK] %s ok id=%s version=%s entry=%s files=%u runtime=%s sig=%s sandbox=ready\n",
           updating ? "update" : "install", b.id, b.version, b.entry, b.nfiles,
           b.runtime, sigalg);
    return 0;
}
static int install_bundle(const char *bundle_path, int updating, int allow_unsigned) {
    u32 n = 0;
    if (flat_read_file(bundle_path, fp_raw, sizeof(fp_raw), &n) != 0) {
        printf("[FLATPAK] FAIL okuyamadi %s\n", bundle_path); return -1;
    }
    return install_mem(fp_raw, n, updating, allow_unsigned, bundle_path);
}
static int install_remote(const char *url, int updating, int allow_unsigned) {
    u32 n = 0;
    static struct https_req_opts o;
    for (u32 i = 0; i < sizeof(o); i++) ((u8 *)&o)[i] = 0;
    o.method = "GET";
    int r = https_request(url, 0, &o, (char *)fp_raw, sizeof(fp_raw) - 1, &n);
    if (r != 0) {
        printf("[FLATPAK] FAIL uzak indirme code=%d url=%s\n", r, url); return -1;
    }
    fp_raw[n] = 0;
    const u8 *body = fp_raw;
    for (u32 i = 0; i + 3 < n; i++) {
        if (fp_raw[i] == '\r' && fp_raw[i+1] == '\n' &&
            fp_raw[i+2] == '\r' && fp_raw[i+3] == '\n') {
            body = fp_raw + i + 4; break;
        }
    }
    u32 blen = (u32)((fp_raw + n) - body);
    printf("[FLATPAK] remote-fetch ok url=%s bytes=%u\n", url, blen);
    return install_mem(body, blen, updating, allow_unsigned, url);
}
static int do_install(int argc, char **argv, int updating) {
    int allow = 0; const char *src = 0;
    for (int i = 2; i < argc; i++) {
        if (strcmp(argv[i], "--allow-unsigned") == 0) allow = 1;
        else if (!src) src = argv[i];
        else { usage(); return 2; }
    }
    if (!src) { usage(); return 2; }
    if (strncmp(src, "https://", 8) == 0)
        return install_remote(src, updating, allow) == 0 ? 0 : 1;
    return install_bundle(src, updating, allow) == 0 ? 0 : 1;
}
static int cmd_list(void) {
    DIR *d = opendir(FP_APP);
    if (!d) { printf("[FLATPAK] list bos (depo yok)\n"); return 0; }
    struct dirent *de;
    int count = 0;
    while ((de = readdir(d)) != 0) {
        if (de->d_name[0] == '.') continue;
        char dir[80], meta[96];
        path_join(dir, sizeof(dir), FP_APP, de->d_name);
        path_join(meta, sizeof(meta), dir, "meta");
        char id[64], ver[16], entry[32];
        if (flat_meta_get(meta, "id", id, sizeof(id)) != 0) continue;
        if (flat_meta_get(meta, "version", ver, sizeof(ver)) != 0) ver[0] = 0;
        if (flat_meta_get(meta, "entry", entry, sizeof(entry)) != 0) entry[0] = 0;
        printf("[FLATPAK] app id=%s version=%s entry=%s dir=%s\n",
               id, ver, entry, de->d_name);
        count++;
    }
    closedir(d);
    printf("[FLATPAK] list count=%d runtime=org.freedesktop.Platform/23.08\n", count);
    return 0;
}
static int cmd_run(const char *id, int argc, char **argv, int argi) {
    char appdir[80], filesdir[80], metapath[96], filepath[128];
    app_paths(id, appdir, filesdir, metapath, filepath);
    char entry[32];
    if (flat_meta_get(metapath, "entry", entry, sizeof(entry)) != 0) {
        printf("[FLATPAK] FAIL kurulu degil id=%s\n", id); return -1;
    }
    path_join(filepath, sizeof(filepath), filesdir, entry);
    if (access(filepath, 0) != 0) {
        printf("[FLATPAK] FAIL giris yok id=%s entry=%s\n", id, entry); return -1;
    }
    char rt[80], rtver[16];
    path_join(rt, sizeof(rt), FP_RT, "meta");
    if (flat_meta_get(rt, "id", rtver, sizeof(rtver)) != 0) {
        printf("[FLATPAK] FAIL runtime yok\n"); return -1;
    }
    struct u_sandbox cfg;
    for (u32 i = 0; i < sizeof(cfg); i++) ((u8 *)&cfg)[i] = 0;
    cfg.flags = U_SBX_NET_DENY | U_SBX_PID_VIEW;
    for (u32 i = 0; appdir[i] && i < 63; i++) cfg.root[i] = appdir[i];
    if (u_unshare(U_CLONE_NEWUSER | U_CLONE_NEWNS | U_CLONE_NEWPID |
                  U_CLONE_NEWNET | U_CLONE_NEWIPC | U_CLONE_NEWUTS |
                  U_CLONE_NEWCGROUP) != 0) {
        printf("[FLATPAK] FAIL unshare namespace id=%s\n", id); return -1;
    }
    if (mountns64_add_std(appdir) != 0 ||
        u_mountns_add(appdir, "/app", 0) != 0) {
        printf("[FLATPAK] FAIL mount namespace id=%s\n", id); return -1;
    }
    if (chdir(appdir) != 0) {
        printf("[FLATPAK] FAIL chdir %s\n", appdir); return -1;
    }
    if (u_sandbox(1, &cfg) != 0) {
        printf("[FLATPAK] FAIL sandbox uygulanamadi id=%s\n", id); return -1;
    }
    if (seccomp64_apply_sandbox_filter() != 0) {
        printf("[FLATPAK] FAIL seccomp filtresi id=%s\n", id); return -1;
    }
    printf("[FLATPAK] run id=%s sandbox=net-off,fs-root,pid=1,seccomp=on,mnt=on root=%s\n", id, appdir);
    char *av[24];
    int ac = 0;
    av[ac++] = entry;
    for (int i = argi; i < argc && ac < 22; i++) av[ac++] = argv[i];
    av[ac] = 0;
    char *env[] = { "PATH=/boot/apps", "HOME=/var/lib/flatpak", 0 };
    execve(filepath, av, env);
    printf("[FLATPAK] FAIL exec %s\n", filepath);
    return -1;
}
static int remove_app(const char *id) {
    char appdir[80], filesdir[80], metapath[96], filepath[128], entry[32];
    app_paths(id, appdir, filesdir, metapath, filepath);
    if (flat_meta_get(metapath, "entry", entry, sizeof(entry)) != 0) {
        printf("[FLATPAK] FAIL kurulu degil id=%s\n", id); return -1;
    }
    path_join(filepath, sizeof(filepath), filesdir, entry);
    unlink(filepath);
    rmdir(filesdir);
    unlink(metapath);
    if (rmdir(appdir) != 0) {
        printf("[FLATPAK] FAIL dizin silinemedi id=%s\n", id); return -1;
    }
    printf("[FLATPAK] uninstall ok id=%s\n", id);
    return 0;
}
static int cmd_info(const char *id) {
    char appdir[80], filesdir[80], metapath[96], filepath[128];
    app_paths(id, appdir, filesdir, metapath, filepath);
    char ver[16], entry[32], rt[64], sha[80];
    if (flat_meta_get(metapath, "id", ver, sizeof(ver)) != 0) {
        printf("[FLATPAK] FAIL kurulu degil id=%s\n", id); return -1;
    }
    flat_meta_get(metapath, "version", ver, sizeof(ver));
    flat_meta_get(metapath, "entry", entry, sizeof(entry));
    flat_meta_get(metapath, "runtime", rt, sizeof(rt));
    flat_meta_get(metapath, "sha256", sha, sizeof(sha));
    printf("[FLATPAK] info id=%s version=%s entry=%s runtime=%s sha256=%s\n",
           id, ver, entry, rt, sha);
    return 0;
}
static int cmd_remote(int argc, char **argv) {
    if (flat_mkdir_p(FP_ROOT) != 0) return -1;
    char dir[80]; path_join(dir, sizeof(dir), FP_ROOT, "remotes");
    if (argc >= 4 && strcmp(argv[1], "remote-add") == 0) {
        if (flat_mkdir_p(dir) != 0) return -1;
        char name[32]; u32 nl = 0;
        for (const char *p = argv[2]; *p && nl < 31; p++) {
            if (*p == '/' || *p == '.') name[nl++] = '_'; else name[nl++] = *p;
        }
        name[nl] = 0;
        char path[80]; path_join(path, sizeof(path), dir, name);
        char txt[160];
        snprintf(txt, sizeof(txt), "name=%s\nurl=%s\n", argv[2], argv[3]);
        if (flat_write_file(path, (const u8 *)txt, (u32)strlen(txt)) != 0) return -1;
        printf("[FLATPAK] remote-add ok name=%s url=%s\n", argv[2], argv[3]);
        return 0;
    }
    if (argc >= 2 && strcmp(argv[1], "remotes") == 0) {
        DIR *d = opendir(dir);
        int count = 0;
        if (d) {
            struct dirent *de;
            while ((de = readdir(d)) != 0) {
                if (de->d_name[0] == '.') continue;
                char path[80], nm[32], url[96];
                path_join(path, sizeof(path), dir, de->d_name);
                if (flat_meta_get(path, "name", nm, sizeof(nm)) == 0 &&
                    flat_meta_get(path, "url", url, sizeof(url)) == 0) {
                    printf("[FLATPAK] remote name=%s url=%s\n", nm, url);
                    count++;
                }
            }
            closedir(d);
        }
        printf("[FLATPAK] remotes count=%d\n", count);
        return 0;
    }
    return -2;
}
static int cmd_build(int argc, char **argv) {
    if (argc < 7) { usage(); return -2; }
    static u8 data[65536];
    u32 n = 0;
    if (flat_read_file(argv[6], data, sizeof(data), &n) != 0) {
        printf("[FLATPAK] build FAIL okuyamadi %s\n", argv[6]); return -1;
    }
    const char *fname = argv[6];
    for (const char *p = argv[6]; *p; p++) if (*p == '/') fname = p + 1;
    char ep[48];
    if (strcmp(argv[4], "auto") == 0) {
        u32 l = (u32)strlen(fname);
        if (l > 31) l = 31;
        for (u32 i = 0; i < l; i++) ep[i] = fname[i];
        ep[l] = 0;
    } else {
        u32 l = (u32)strlen(argv[4]); if (l > 31) l = 31;
        for (u32 i = 0; i < l; i++) ep[i] = argv[4][i];
        ep[l] = 0;
    }
    if (flat_bundle_write(argv[5], argv[2], argv[3], ep,
                          "org.freedesktop.Platform/x86_64/23.08",
                          ep, data, n) != 0) {
        printf("[FLATPAK] build FAIL yazma %s\n", argv[5]); return -1;
    }
    printf("[FLATPAK] build ok id=%s version=%s entry=%s out=%s size=%u\n",
           argv[2], argv[3], ep, argv[5], n);
    return 0;
}
void _start(long argc, char **argv, char **envp) {
    (void)envp;
    if (argc < 2) { usage(); u_exit(2); }
    const char *cmd = argv[1];
    int rc = 2;
    if (strcmp(cmd, "init") == 0) {
        if (ensure_dirs() == 0 && ensure_runtime() == 0) {
            printf("[FLATPAK] init ok root=/var/lib/flatpak runtime=embed\n"); rc = 0;
        } else { printf("[FLATPAK] init FAIL\n"); rc = 1; }
    } else if (strcmp(cmd, "install") == 0) {
        rc = do_install((int)argc, argv, 0);
    } else if (strcmp(cmd, "update") == 0) {
        rc = do_install((int)argc, argv, 1);
    } else if (strcmp(cmd, "list") == 0) {
        rc = cmd_list();
    } else if (strcmp(cmd, "run") == 0) {
        if (argc < 3) { usage(); rc = 2; }
        else {
            int argi = 3;
            if (argi < argc && strcmp(argv[argi], "--") == 0) argi++;
            rc = cmd_run(argv[2], (int)argc, argv, argi);
        }
    } else if (strcmp(cmd, "uninstall") == 0) {
        if (argc < 3) { usage(); rc = 2; }
        else { rc = remove_app(argv[2]) == 0 ? 0 : 1; }
    } else if (strcmp(cmd, "info") == 0) {
        if (argc < 3) { usage(); rc = 2; }
        else { rc = cmd_info(argv[2]) == 0 ? 0 : 1; }
    } else if (strcmp(cmd, "remote-add") == 0 || strcmp(cmd, "remotes") == 0) {
        int r = cmd_remote((int)argc, argv);
        rc = (r == 0) ? 0 : (r == -2 ? 2 : 1);
    } else if (strcmp(cmd, "build") == 0) {
        rc = cmd_build((int)argc, argv) == 0 ? 0 : 1;
    } else {
        usage(); rc = 2;
    }
    u_exit(rc);
}

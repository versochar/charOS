/* Faz 4.3: minimal OSTree benzeri icerik deposu CLI.
 * Kullanim: wostree64dyn init|commit|verify|checkout|refs ... */
#include "user64/flat64.h"

static void usage(void) {
    printf("kullanim: wostree init <repo>\n"
           "          wostree commit <repo> <ref> <dosya>\n"
           "          wostree verify <repo> <ref>\n"
           "          wostree checkout <repo> <ref> <cikti>\n"
           "          wostree refs <repo>\n"
           "          wostree commit-signed <repo> <ref> <dosya> <imza> <keyid>\n"
           "          wostree verify-signed <repo> <ref>\n"
           "          wostree commit-gvariant <repo> <ref> <commit> <commitmeta>\n"
           "          wostree show-gvariant <repo> <ref>\n"
           "          wostree verify-gvariant <repo> <ref>\n"
           "          wostree sign-gvariant <repo> <ref> <imza64>\n");
}
static void join(char *out, u32 cap, const char *a, const char *b) {
    u32 o = 0;
    for (u32 i = 0; a[i] && o + 1 < cap; i++) out[o++] = a[i];
    if (o > 0 && out[o-1] != '/' && o + 1 < cap) out[o++] = '/';
    for (u32 i = 0; b[i] && o + 1 < cap; i++) out[o++] = b[i];
    out[o] = 0;
}
void _start(long argc, char **argv, char **envp) {
    (void)envp;
    static u8 buf[65536];
    if (argc < 3) { usage(); u_exit(2); }
    const char *cmd = argv[1], *repo = argv[2];
    if (strcmp(cmd, "init") == 0) {
        if (flat_repo_init(repo) != 0) { printf("[OSTREE] init FAIL %s\n", repo); u_exit(1); }
        printf("[OSTREE] init ok repo=%s mode=content-addressed\n", repo);
        u_exit(0);
    }
    if (strcmp(cmd, "commit") == 0) {
        if (argc < 5) { usage(); u_exit(2); }
        u32 n = 0;
        if (flat_read_file(argv[4], buf, sizeof(buf), &n) != 0) {
            printf("[OSTREE] commit FAIL read %s\n", argv[4]); u_exit(1);
        }
        char hex[65];
        if (flat_repo_store(repo, argv[3], buf, n, hex) != 0) {
            printf("[OSTREE] commit FAIL store ref=%s\n", argv[3]); u_exit(1);
        }
        printf("[OSTREE] commit ok ref=%s sha256=%s size=%u\n", argv[3], hex, n);
        u_exit(0);
    }
    if (strcmp(cmd, "verify") == 0) {
        if (argc < 4) { usage(); u_exit(2); }
        u32 sz = 0;
        if (flat_repo_verify(repo, argv[3], &sz) != 0) {
            printf("[OSTREE] verify FAIL ref=%s\n", argv[3]); u_exit(1);
        }
        printf("[OSTREE] verify ok ref=%s size=%u\n", argv[3], sz);
        u_exit(0);
    }
    if (strcmp(cmd, "checkout") == 0) {
        if (argc < 5) { usage(); u_exit(2); }
        if (flat_repo_checkout(repo, argv[3], argv[4]) != 0) {
            printf("[OSTREE] checkout FAIL ref=%s\n", argv[3]); u_exit(1);
        }
        printf("[OSTREE] checkout ok ref=%s out=%s\n", argv[3], argv[4]);
        u_exit(0);
    }
    if (strcmp(cmd, "commit-signed") == 0) {
        if (argc < 7) { usage(); u_exit(2); }
        static u8 sbuf[512];
        u32 sn = 0, n = 0;
        if (flat_read_file(argv[5], sbuf, sizeof(sbuf), &sn) != 0 || sn < 64) {
            printf("[OSTREE] commit-signed FAIL imza dosyasi %s\n", argv[5]); u_exit(1);
        }
        if (flat_read_file(argv[4], buf, sizeof(buf), &n) != 0) {
            printf("[OSTREE] commit-signed FAIL veri %s\n", argv[4]); u_exit(1);
        }
        if (flat_repo_store_signed(repo, argv[3], buf, n, argv[6], sbuf, sn) != 0) {
            printf("[OSTREE] commit-signed FAIL store ref=%s\n", argv[3]); u_exit(1);
        }
        printf("[OSTREE] commit-signed ok ref=%s keyid=%s siglen=%u\n",
               argv[3], argv[6], sn);
        u_exit(0);
    }
    if (strcmp(cmd, "verify-signed") == 0) {
        if (argc < 4) { usage(); u_exit(2); }
        u32 sz = 0;
        if (flat_repo_verify_signed(repo, argv[3], &sz) != 0) {
            printf("[OSTREE] verify-signed FAIL ref=%s\n", argv[3]); u_exit(1);
        }
        printf("[OSTREE] verify-signed ok ref=%s size=%u\n", argv[3], sz);
        u_exit(0);
    }
    if (strcmp(cmd, "commit-gvariant") == 0) {
        if (argc < 6) { usage(); u_exit(2); }
        static u8 cbuf[65536], mbuf[4096];
        u32 clen = 0, mlen = 0;
        if (flat_read_file(argv[4], cbuf, sizeof(cbuf), &clen) != 0) {
            printf("[OSTREE] commit-gvariant FAIL commit dosyasi %s\n", argv[4]); u_exit(1);
        }
        if (flat_read_file(argv[5], mbuf, sizeof(mbuf), &mlen) != 0) {
            printf("[OSTREE] commit-gvariant FAIL commitmeta dosyasi %s\n", argv[5]); u_exit(1);
        }
        char hex[65];
        if (flat_repo_store_ostree(repo, argv[3], cbuf, clen, mbuf, mlen, hex) != 0) {
            printf("[OSTREE] commit-gvariant FAIL store ref=%s\n", argv[3]); u_exit(1);
        }
        printf("[OSTREE] commit-gvariant ok ref=%s sha256=%s size=%u meta=%u\n",
               argv[3], hex, clen, mlen);
        u_exit(0);
    }
    if (strcmp(cmd, "show-gvariant") == 0) {
        if (argc < 4) { usage(); u_exit(2); }
        static u8 cbuf[65536];
        u32 clen = 0;
        struct flat_ostree_commit ci;
        if (flat_repo_load_ostree(repo, argv[3], cbuf, sizeof(cbuf), &clen, &ci) != 0) {
            printf("[OSTREE] show-gvariant FAIL ref=%s\n", argv[3]); u_exit(1);
        }
        char rh[65], ph[65], mh[65];
        flat_hex_string(ci.root, 32, rh);
        flat_hex_string(ci.root_meta, 32, mh);
        if (ci.has_parent) flat_hex_string(ci.parent, 32, ph);
        else ph[0] = 0;
        printf("[OSTREE] show-gvariant ok ref=%s subject=%s body=%s timestamp=%u parent=%s root=%s rootmeta=%s\n",
               ci.ref, ci.subject, ci.body, (u32)ci.timestamp, ph, rh, mh);
        u_exit(0);
    }
    if (strcmp(cmd, "verify-gvariant") == 0) {
        if (argc < 4) { usage(); u_exit(2); }
        u32 sz = 0;
        if (flat_repo_verify_ostree(repo, argv[3], &sz) != 0) {
            printf("[OSTREE] verify-gvariant FAIL ref=%s\n", argv[3]); u_exit(1);
        }
        printf("[OSTREE] verify-gvariant ok ref=%s size=%u\n", argv[3], sz);
        u_exit(0);
    }
    if (strcmp(cmd, "sign-gvariant") == 0) {
        if (argc < 5) { usage(); u_exit(2); }
        static u8 sig[128], meta[256];
        u32 sn = 0;
        if (flat_read_file(argv[4], sig, sizeof(sig), &sn) != 0 || sn != 64) {
            printf("[OSTREE] sign-gvariant FAIL imza dosyasi %s\n", argv[4]); u_exit(1);
        }
        int mn = flat_ostree_commitmeta_build(sig, meta, sizeof(meta));
        if (mn <= 0) {
            printf("[OSTREE] sign-gvariant FAIL commitmeta uretimi\n"); u_exit(1);
        }
        if (flat_repo_store_ostree_meta(repo, argv[3], meta, (u32)mn) != 0) {
            printf("[OSTREE] sign-gvariant FAIL store ref=%s\n", argv[3]); u_exit(1);
        }
        printf("[OSTREE] sign-gvariant ok ref=%s meta=%d siglen=64\n", argv[3], mn);
        u_exit(0);
    }
    if (strcmp(cmd, "refs") == 0) {
        char dir[80], file[96];
        join(dir, sizeof(dir), repo, "refs");
        DIR *d = opendir(dir);
        if (!d) { printf("[OSTREE] refs FAIL %s\n", dir); u_exit(1); }
        struct dirent *de;
        int count = 0;
        while ((de = readdir(d)) != 0) {
            if (de->d_name[0] == '.') continue;
            join(file, sizeof(file), dir, de->d_name);
            char ref[80], sha[65];
            if (flat_meta_get(file, "ref", ref, sizeof(ref)) == 0 &&
                flat_meta_get(file, "sha256", sha, sizeof(sha)) == 0) {
                printf("[OSTREE] ref=%s sha256=%s\n", ref, sha);
                count++;
            }
        }
        closedir(d);
        printf("[OSTREE] refs count=%d\n", count);
        u_exit(0);
    }
    usage();
    u_exit(2);
}

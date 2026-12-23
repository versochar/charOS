/* Faz 4.3: bubblewrap benzeri sandbox baslatici.
 * Desteklenen alt kume: --unshare-all, --unshare-net, --unshare-pid,
 * --ro-bind SRC DST, --bind SRC DST, --tmpfs DST (yalniz kabul),
 * --die-with-parent, --chdir DIR, -- <komut> [arg...].
 * Gercek mount namespace yoktur; ilk bind kaynagi cekirdek sandbox kokudur. */
#include "user64/charos64.h"
#include "user64/seccomp64.h"
#include "user64/mountns64.h"

static void usage(void) {
    printf("kullanim: wbwrap [--unshare-all|--unshare-net|--unshare-pid] "
           "[--ro-bind SRC DST|--bind SRC DST] [--tmpfs DST] [--] <komut> [arg...]\n");
}
void _start(long argc, char **argv, char **envp) {
    u32 flags = 0, nsflags = 0;
    int ro = 0, have_root = 0;
    char root[64] = "";
    struct { char src[64]; char dst[64]; u32 mf; } binds[4];
    int nbinds = 0;
    int i = 1;
    while (i < argc) {
        const char *a = argv[i];
        if (strcmp(a, "--") == 0) { i++; break; }
        if (strcmp(a, "--unshare-all") == 0) {
            flags |= U_SBX_NET_DENY | U_SBX_PID_VIEW;
            nsflags |= U_CLONE_NEWUSER | U_CLONE_NEWNS | U_CLONE_NEWPID |
                       U_CLONE_NEWNET | U_CLONE_NEWIPC | U_CLONE_NEWUTS |
                       U_CLONE_NEWCGROUP;
            i++; continue;
        }
        if (strcmp(a, "--unshare-net") == 0) { flags |= U_SBX_NET_DENY; nsflags |= U_CLONE_NEWNET; i++; continue; }
        if (strcmp(a, "--unshare-pid") == 0) { flags |= U_SBX_PID_VIEW; nsflags |= U_CLONE_NEWPID; i++; continue; }
        if (strcmp(a, "--unshare-user") == 0) { nsflags |= U_CLONE_NEWUSER; i++; continue; }
        if (strcmp(a, "--unshare-mnt") == 0) { nsflags |= U_CLONE_NEWNS; i++; continue; }
        if (strcmp(a, "--unshare-ipc") == 0) { nsflags |= U_CLONE_NEWIPC; i++; continue; }
        if (strcmp(a, "--unshare-uts") == 0) { nsflags |= U_CLONE_NEWUTS; i++; continue; }
        if (strcmp(a, "--unshare-cgroup") == 0) { nsflags |= U_CLONE_NEWCGROUP; i++; continue; }
        if (strcmp(a, "--share-net") == 0) { flags &= ~U_SBX_NET_DENY; nsflags &= ~U_CLONE_NEWNET; i++; continue; }
        if (strcmp(a, "--die-with-parent") == 0) { i++; continue; }
        if (strcmp(a, "--ro-bind") == 0 || strcmp(a, "--bind") == 0) {
            if (i + 2 >= argc) { usage(); u_exit(2); }
            int isro = (strcmp(a, "--ro-bind") == 0);
            if (!have_root) {
                u32 l = (u32)strlen(argv[i + 1]);
                if (l >= sizeof(root)) l = sizeof(root) - 1;
                memcpy(root, argv[i + 1], l); root[l] = 0;
                have_root = 1; ro = isro;
            }
            if (nbinds < 4) {
                u32 l1 = (u32)strlen(argv[i + 1]); if (l1 > 63) l1 = 63;
                u32 l2 = (u32)strlen(argv[i + 2]); if (l2 > 63) l2 = 63;
                memcpy(binds[nbinds].src, argv[i + 1], l1); binds[nbinds].src[l1] = 0;
                memcpy(binds[nbinds].dst, argv[i + 2], l2); binds[nbinds].dst[l2] = 0;
                binds[nbinds].mf = isro ? U_MNT_RO : 0u;
                nbinds++;
            }
            i += 3; continue;
        }
        if (strcmp(a, "--tmpfs") == 0) {
            if (i + 1 >= argc) { usage(); u_exit(2); }
            i += 2; continue;
        }
        if (strcmp(a, "--chdir") == 0) {
            if (i + 1 >= argc) { usage(); u_exit(2); }
            (void)chdir(argv[i + 1]);
            i += 2; continue;
        }
        if (a[0] == '-') { printf("[BWRAP] FAIL bilinmeyen secenek %s\n", a); u_exit(2); }
        break;
    }
    if (i >= argc) { usage(); u_exit(2); }
    if (!have_root || root[0] != '/') {
        printf("[BWRAP] FAIL --bind/--ro-bind kaynagi gerekli\n"); u_exit(2);
    }
    struct u_sandbox cfg;
    for (u32 k = 0; k < sizeof(cfg); k++) ((u8 *)&cfg)[k] = 0;
    cfg.flags = flags | (ro ? U_SBX_ROOT_RO : 0u);
    u32 rl = (u32)strlen(root);
    if (rl > 63) rl = 63;
    memcpy(cfg.root, root, rl); cfg.root[rl] = 0;
    char cmd[80];
    if (argv[i][0] == '/') {
        u32 l = (u32)strlen(argv[i]); if (l >= sizeof(cmd)) l = sizeof(cmd) - 1;
        memcpy(cmd, argv[i], l); cmd[l] = 0;
    } else {
        snprintf(cmd, sizeof(cmd), "/boot/apps/%s", argv[i]);
    }
    if (nsflags && u_unshare(nsflags) != 0) {
        printf("[BWRAP] FAIL unshare 0x%x\n", nsflags); u_exit(1);
    }
    if (mountns64_add_std(root) != 0) {
        printf("[BWRAP] FAIL mount namespace\n"); u_exit(1);
    }
    for (int bi = 0; bi < nbinds; bi++) {
        if (strcmp(binds[bi].dst, "/") == 0) continue;
        if (u_mountns_add(binds[bi].src, binds[bi].dst, binds[bi].mf) != 0) {
            printf("[BWRAP] FAIL bind %s -> %s\n", binds[bi].src, binds[bi].dst);
            u_exit(1);
        }
    }
    (void)chdir(root);
    if (u_sandbox(1, &cfg) != 0) {
        printf("[BWRAP] FAIL sandbox uygulanamadi root=%s\n", root); u_exit(1);
    }
    if (seccomp64_apply_sandbox_filter() != 0) {
        printf("[BWRAP] FAIL seccomp filtresi\n"); u_exit(1);
    }
    printf("[BWRAP] exec root=%s ro=%d net=%s pid=%s seccomp=on mnt=on cmd=%s\n",
           root, ro, (cfg.flags & U_SBX_NET_DENY) ? "off" : "on",
           (cfg.flags & U_SBX_PID_VIEW) ? "ns1" : "host", cmd);
    char *av[32];
    int ac = 0;
    for (int k = i; k < argc && ac < 31; k++) av[ac++] = argv[k];
    av[ac] = 0;
    execve(cmd, av, envp);
    printf("[BWRAP] FAIL exec %s\n", cmd);
    u_exit(1);
}

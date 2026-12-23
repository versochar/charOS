/* Faz 4.3: Flatpak/bubblewrap sandbox dogrulama uygulamasi.
 * Cekirdek SYS_SANDBOX ilkesini pozitif/negatif senaryolarla sinar. */
#include "user64/charos64.h"

static void capse_selftest(void) {
    int fail = 0;
    struct u_caps c0;
    if (u_capget(&c0) != 0 || c0.eff == 0) fail |= 1;
    u32 all = U_CLONE_NEWUSER | U_CLONE_NEWNS | U_CLONE_NEWPID |
              U_CLONE_NEWNET | U_CLONE_NEWIPC | U_CLONE_NEWUTS |
              U_CLONE_NEWCGROUP;
    if (u_unshare(all) != 0) fail |= 2;
    struct u_ns_info ni;
    for (u32 i = 0; i < sizeof(ni); i++) ((u8 *)&ni)[i] = 0;
    if (u_nsget(&ni) != 0) fail |= 4;
    if (!ni.user || !ni.mnt || !ni.pid || !ni.net || !ni.ipc ||
        !ni.uts || !ni.cgroup || ni.vpid != 1) fail |= 8;
    if (u_uts(1, "ns-charos", 9) != 0) fail |= 16;
    char hb[32];
    for (u32 i = 0; i < sizeof(hb); i++) hb[i] = 0;
    if (u_uts(0, hb, 32) != 0 || strcmp(hb, "ns-charos") != 0) fail |= 32;
    struct u_caps c;
    if (u_capget(&c) != 0) fail |= 64;
    u32 drop = (1u << U_CAP_SYS_ADMIN) | (1u << U_CAP_SETUID) |
               (1u << U_CAP_SETGID);
    c.eff &= ~drop; c.perm &= ~drop; c.inh = 0;
    if (u_capset(&c) != 0) fail |= 128;
    struct u_caps c2;
    if (u_capget(&c2) != 0 || (c2.eff & drop) != 0) fail |= 256;
    if (u_uts(1, "bad", 3) == 0) fail |= 512;
    if (u_setuid(123) == 0) fail |= 1024;
    if (u_socket(AF_INET, SOCK_STREAM, 0) >= 0) fail |= 2048;
    if (getpid() != 1) fail |= 4096;
    if (fail) {
        printf("[CAPNS] FAIL mask=%d ns=%u/%u/%u/%u/%u/%u/%u vpid=%u host=%s\n",
               fail, ni.user, ni.mnt, ni.pid, ni.net, ni.ipc, ni.uts,
               ni.cgroup, ni.vpid, hb);
        u_exit(1);
    }
    printf("[CAPNS] PASS user=%u mnt=%u pid=%u net=%u ipc=%u uts=%u "
           "cg=%u vpid=%u caps=%x host=%s\n",
           ni.user, ni.mnt, ni.pid, ni.net, ni.ipc, ni.uts, ni.cgroup,
           ni.vpid, c2.eff, hb);
    u_exit(0);
}

static int nsmap_write(const char *path, const char *txt) {
    int fd = open(path, O_WRONLY);
    if (fd < 0) return -1;
    long n = write(fd, txt, strlen(txt));
    close(fd);
    return n == (long)strlen(txt) ? 0 : -1;
}
static int nsmap_read(const char *path, char *out, u32 cap) {
    int fd = open(path, O_RDONLY);
    if (fd < 0 || cap < 2) return -1;
    long n = read(fd, out, cap - 1);
    close(fd);
    if (n < 0) return -1;
    out[n] = 0;
    return (int)n;
}
static void nsmap_selftest(void) {
    int fail = 0;
    struct u_ns_info n0, n1;
    for (u32 i = 0; i < sizeof(n0); i++) ((u8 *)&n0)[i] = 0;
    if (u_nsget(&n0) != 0) fail |= 1;
    if (u_unshare(U_CLONE_NEWUSER) != 0) fail |= 2;
    for (u32 i = 0; i < sizeof(n1); i++) ((u8 *)&n1)[i] = 0;
    if (u_nsget(&n1) != 0 || !n1.user || n1.user == n0.user) fail |= 4;
    long pre_uid = u_getuid();
    if (pre_uid != 65534) fail |= 8;
    char b[128];
    if (nsmap_read("/proc/self/uid_map", b, sizeof(b)) < 0 || b[0] != 0) fail |= 16;
    if (nsmap_read("/proc/self/setgroups", b, sizeof(b)) < 0 || strcmp(b, "allow\n") != 0) fail |= 32;
    if (nsmap_write("/proc/self/uid_map", "1000 0 1\n") != 0) fail |= 64;
    if (nsmap_write("/proc/self/setgroups", "deny\n") != 0) fail |= 128;
    if (nsmap_write("/proc/self/gid_map", "2000 0 1\n") != 0) fail |= 256;
    if (nsmap_read("/proc/self/uid_map", b, sizeof(b)) < 0 || strcmp(b, "1000 0 1\n") != 0) fail |= 512;
    if (nsmap_read("/proc/self/gid_map", b, sizeof(b)) < 0 || strcmp(b, "2000 0 1\n") != 0) fail |= 1024;
    if (nsmap_read("/proc/self/setgroups", b, sizeof(b)) < 0 || strcmp(b, "deny\n") != 0) fail |= 2048;
    if (u_getuid() != 1000) fail |= 4096;
    if (u_getgid() != 2000) fail |= 8192;
    if (u_setuid(1000) != 0) fail |= 16384;
    if (u_setuid(0) == 0) fail |= 32768;
    if (nsmap_write("/proc/self/uid_map", "0 0 1\n") == 0) fail |= 65536;
    if (nsmap_write("/proc/self/setgroups", "allow\n") == 0) fail |= 131072;
    /* ic ice user namespace: 0 -> parent 1000 -> init 0; 0 -> parent 2000 -> init 0 */
    if (u_unshare(U_CLONE_NEWUSER) != 0) fail |= 262144;
    if (nsmap_write("/proc/self/uid_map", "0 1000 1\n") != 0) fail |= 524288;
    if (nsmap_write("/proc/self/setgroups", "deny\n") != 0) fail |= 1048576;
    if (nsmap_write("/proc/self/gid_map", "0 2000 1\n") != 0) fail |= 2097152;
    if (u_getuid() != 0) fail |= 4194304;
    if (u_getgid() != 0) fail |= 8388608;
    if (fail) {
        printf("[NSMAP] FAIL mask=%d ns=%u->%u pre=%ld uid=%ld gid=%ld\n",
               fail, n0.user, n1.user, pre_uid, u_getuid(), u_getgid());
        u_exit(1);
    }
    printf("[NSMAP] PASS ns=%u->%u pre=%ld uid=%ld gid=%ld nested=%ld/%ld\n",
           n0.user, n1.user, pre_uid, 1000L, 2000L, u_getuid(), u_getgid());
    u_exit(0);
}

void _start(long argc, char **argv, char **envp) {
    (void)envp;
    if (argc > 1 && argv && argv[1] && strcmp(argv[1], "capse") == 0) {
        capse_selftest();
        u_exit(1);
    }
    if (argc > 1 && argv && argv[1] && strcmp(argv[1], "nsmap") == 0) {
        nsmap_selftest();
        u_exit(1);
    }
    const char *tag = (argc > 1 && argv && argv[1]) ? argv[1] : "app";
    struct u_sandbox_stat st;
    for (u32 i = 0; i < sizeof(st); i++) ((u8 *)&st)[i] = 0;
    if (u_sandbox(2, &st) != 0 || !st.on) {
        printf("[SANDBOX] FAIL tag=%s sandbox yok\n", tag);
        u_exit(1);
    }
    int fail = 0;
    /* 1) yasak okuma: /etc/i3/config */
    int fd = open("/etc/i3/config", O_RDONLY);
    if (fd >= 0) { fail |= 1; close(fd); }
    /* 2) kok disina yazma: /tmp/escape */
    fd = open("/tmp/escape", O_WRONLY | O_CREAT | O_TRUNC);
    if (fd >= 0) { fail |= 2; close(fd); }
    /* 3) ag kapaliysa socket reddi */
    int net_denied = (st.flags & U_SBX_NET_DENY) != 0;
    if (net_denied) {
        int s = socket(AF_INET, SOCK_STREAM, 0);
        if (s >= 0) { fail |= 4; close(s); }
    }
    /* 4) yetki yukseltme reddi + seccomp cBPF (getuid/kill reddi) */
    if (u_setuid(0) == 0) fail |= 8;
    int sc_ok = (u_getuid() == -1);
    if (!sc_ok) fail |= 128;
    /* 5) pid gorunumu */
    int pidok = 1;
    if (st.flags & U_SBX_PID_VIEW) pidok = (getpid() == 1);
    if (!pidok) fail |= 16;
    /* 6) sandbox kokune yazma (RO ise beklenen ret) */
    char out[80];
    int n = 0;
    for (const char *p = st.root; *p && n < 70; p++) out[n++] = *p;
    const char *fn = "/probe.out";
    for (int i = 0; fn[i] && n < 78; i++) out[n++] = fn[i];
    out[n] = 0;
    int write_ok = 1;
    if (!(st.flags & U_SBX_ROOT_RO)) {
        fd = open(out, O_WRONLY | O_CREAT | O_TRUNC);
        if (fd < 0) { write_ok = 0; fail |= 32; }
        else {
            const char *msg = "OK";
            if (write(fd, msg, 2) != 2) { write_ok = 0; fail |= 32; }
            close(fd);
            char rb[4];
            fd = open(out, O_RDONLY);
            if (fd < 0 || read(fd, rb, 2) != 2 || rb[0] != 'O' || rb[1] != 'K') {
                write_ok = 0; fail |= 32;
            }
            if (fd >= 0) close(fd);
            unlink(out);
        }
    } else {
        fd = open(out, O_WRONLY | O_CREAT | O_TRUNC);
        if (fd >= 0) { fail |= 64; close(fd); unlink(out); }
    }
    /* 7) mount namespace: sanal kok ve /app bind gorunumu */
    int mnt_ok = 1;
    if (!(st.flags & U_SBX_ROOT_RO)) {
        fd = open("/probe-virt.out", O_WRONLY | O_CREAT | O_TRUNC);
        if (fd < 0) { mnt_ok = 0; fail |= 256; }
        else { const char *m = "V"; if (write(fd, m, 1) != 1) { mnt_ok = 0; fail |= 256; }
               close(fd); unlink("/probe-virt.out"); }
        if (access("/app", 0) == 0) {
            fd = open("/app/probe-app.out", O_WRONLY | O_CREAT | O_TRUNC);
            if (fd < 0) { mnt_ok = 0; fail |= 512; }
            else { const char *m = "A"; if (write(fd, m, 1) != 1) { mnt_ok = 0; fail |= 512; }
                   close(fd); unlink("/app/probe-app.out"); }
        }
    } else {
        fd = open("/probe-virt.out", O_WRONLY | O_CREAT | O_TRUNC);
        if (fd >= 0) { fail |= 256; close(fd); unlink("/probe-virt.out"); }
    }
    if (fail) {
        printf("[SANDBOX] FAIL tag=%s mask=%d pid=%ld root=%s\n",
               tag, fail, getpid(), st.root);
        u_exit(1);
    }
    printf("[SANDBOX] PASS tag=%s pid=%ld root=%s fsdeny=1 netdeny=%d write=%d ro=%d seccomp=%d mnt=%d\n",
           tag, getpid(), st.root, net_denied, write_ok,
           (st.flags & U_SBX_ROOT_RO) ? 1 : 0, sc_ok, mnt_ok);
    u_exit(0);
}

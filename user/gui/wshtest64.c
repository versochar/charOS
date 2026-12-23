/* charOS kabuk davranis testi (wshtest64): wsh64 -c komutlarini boru
 * stdout ile calistirip cikti/durum dogrular; sonucu /dev/console'a yazar. */
#include "user64/charos64.h"

static long g_cfd = -1;
static int g_checks = 0;
static int g_fails = 0;
static int g4_checks = 0;
static int g4_fails = 0;
static int g5_checks = 0;
static int g5_fails = 0;
static int g6_checks = 0;
static int g6_fails = 0;

static int str_eq(const char *a, const char *b) {
    while (*a && *a == *b) { a++; b++; }
    return *a == *b;
}
static int contains(const char *hay, const char *needle) {
    if (!*needle) return 1;
    for (int i = 0; hay[i]; i++) {
        int j = 0;
        while (needle[j] && hay[i + j] == needle[j]) j++;
        if (!needle[j]) return 1;
    }
    return 0;
}
static void clog(const char *s) {
    if (g_cfd >= 0) (void)u_write_fd((int)g_cfd, s, u_strlen(s));
}
static void log_fail(const char *name, const char *out) {
    clog("[SHELL3] FAIL ");
    clog(name);
    clog(" got=");
    for (int i = 0; out && out[i] && i < 120; i++) {
        char c = out[i];
        if (c == '\n') { clog("\\n"); }
        else { char b[2]; b[0] = c; b[1] = 0; clog(b); }
    }
    clog("\n");
}
static void log_fail4(const char *name, const char *out) {
    clog("[SHELL4] FAIL ");
    clog(name);
    clog(" got=");
    for (int i = 0; out && out[i] && i < 120; i++) {
        char c = out[i];
        if (c == '\n') { clog("\\n"); }
        else { char b[2]; b[0] = c; b[1] = 0; clog(b); }
    }
    clog("\n");
}
static void log_fail5(const char *name, const char *out, int st) {
    clog("[SHELL5] FAIL ");
    clog(name);
    clog(" st=");
    char sb[16]; int sn = 0; int v = st;
    if (v < 0) { clog("-"); v = -v; }
    if (v == 0) sb[sn++] = '0';
    while (v > 0 && sn < 15) { sb[sn++] = (char)('0' + (v % 10)); v /= 10; }
    while (sn > 0) { char b[2]; b[0] = sb[--sn]; b[1] = 0; clog(b); }
    clog(" got=");
    for (int i = 0; out && out[i] && i < 120; i++) {
        char c = out[i];
        if (c == '\n') { clog("\\n"); }
        else { char b[2]; b[0] = c; b[1] = 0; clog(b); }
    }
    clog("\n");
}
static void log_fail6(const char *name, const char *out) {
    clog("[SHELL6] FAIL ");
    clog(name);
    clog(" got=");
    for (int i = 0; out && out[i] && i < 120; i++) {
        char c = out[i];
        if (c == '\n') { clog("\\n"); }
        else { char b[2]; b[0] = c; b[1] = 0; clog(b); }
    }
    clog("\n");
}
static int run_cmd(const char *cmd, char *out, int cap, int *status) {
    int pfd[2];
    if (u_pipe(pfd) != 0) return -1;
    int nullfd = (int)u_open("/dev/null", O_RDONLY);
    if (nullfd < 0) { (void)u_close(pfd[0]); (void)u_close(pfd[1]); return -1; }
    char args[256];
    const char *pre = "wsh64 -c ";
    int o = 0;
    while (pre[o] && o < 250) { args[o] = pre[o]; o++; }
    for (int i = 0; cmd[i] && o < 254; i++) args[o++] = cmd[i];
    args[o] = 0;
    int fds[3] = {nullfd, pfd[1], pfd[1]};
    long pid = u_spawn_child_fds("wsh64", args, fds);
    (void)u_close(pfd[1]);
    (void)u_close(nullfd);
    if (pid < 0) { (void)u_close(pfd[0]); return -1; }
    int n = 0;
    for (;;) {
        if (n >= cap - 1) {
            char tmp[8];
            long r = u_read_fd(pfd[0], tmp, sizeof(tmp));
            if (r <= 0) break;
            continue;
        }
        long r = u_read_fd(pfd[0], out + n, (unsigned long)(cap - 1 - n));
        if (r <= 0) break;
        n += (int)r;
    }
    out[n] = 0;
    (void)u_close(pfd[0]);
    int st = 0;
    long wr = 0;
    while ((wr = u_waitpid(pid, &st, 0)) == 0) u_sleep_ms(1);
    if (status) *status = (wr == pid) ? ((st >> 8) & 0xff) : -1;
    return 0;
}
static void expect(const char *name, const char *cmd, const char *want, int want_status) {
    char out[256];
    int st = 0;
    g_checks++;
    if (run_cmd(cmd, out, sizeof(out), &st) != 0) {
        g_fails++; log_fail(name, "<spawn>"); return;
    }
    int ok = str_eq(out, want);
    if (want_status >= 0 && st != want_status) ok = 0;
    if (!ok) { g_fails++; log_fail(name, out); }
}
static void expect_contains(const char *name, const char *cmd, const char *needle) {
    char out[256];
    int st = 0;
    g_checks++;
    if (run_cmd(cmd, out, sizeof(out), &st) != 0) {
        g_fails++; log_fail(name, "<spawn>"); return;
    }
    if (!contains(out, needle)) { g_fails++; log_fail(name, out); }
}
static void expect_contains_st(const char *name, const char *cmd, const char *needle, int want_status) {
    char out[256];
    int st = 0;
    g_checks++;
    if (run_cmd(cmd, out, sizeof(out), &st) != 0) {
        g_fails++; log_fail(name, "<spawn>"); return;
    }
    if (!contains(out, needle) || (want_status >= 0 && st != want_status)) {
        g_fails++; log_fail(name, out);
    }
}

static void expect4(const char *name, const char *cmd, const char *want, int want_status) {
    char out[256];
    int st = 0;
    g4_checks++;
    if (run_cmd(cmd, out, sizeof(out), &st) != 0) {
        g4_fails++; log_fail4(name, "<spawn>"); return;
    }
    int ok = str_eq(out, want);
    if (want_status >= 0 && st != want_status) ok = 0;
    if (!ok) { g4_fails++; log_fail4(name, out); }
}
static void expect4_contains(const char *name, const char *cmd, const char *needle, int want_status) {
    char out[256];
    int st = 0;
    g4_checks++;
    if (run_cmd(cmd, out, sizeof(out), &st) != 0) {
        g4_fails++; log_fail4(name, "<spawn>"); return;
    }
    int ok = contains(out, needle);
    if (want_status >= 0 && st != want_status) ok = 0;
    if (!ok) { g4_fails++; log_fail4(name, out); }
}

static void expect5(const char *name, const char *cmd, const char *want, int want_status) {
    char out[256];
    int st = 0;
    g5_checks++;
    if (run_cmd(cmd, out, sizeof(out), &st) != 0) {
        g5_fails++; log_fail5(name, "<spawn>", st); return;
    }
    int ok = str_eq(out, want);
    if (want_status >= 0 && st != want_status) ok = 0;
    if (!ok) { g5_fails++; log_fail5(name, out, st); }
}
static void expect5_contains(const char *name, const char *cmd, const char *needle, int want_status) {
    char out[256];
    int st = 0;
    g5_checks++;
    if (run_cmd(cmd, out, sizeof(out), &st) != 0) {
        g5_fails++; log_fail5(name, "<spawn>", st); return;
    }
    int ok = contains(out, needle);
    if (want_status >= 0 && st != want_status) ok = 0;
    if (!ok) { g5_fails++; log_fail5(name, out, st); }
}
static void expect6(const char *name, const char *cmd, const char *want, int want_status) {
    char out[256];
    int st = 0;
    g6_checks++;
    if (run_cmd(cmd, out, sizeof(out), &st) != 0) {
        g6_fails++; log_fail6(name, "<spawn>"); return;
    }
    int ok = str_eq(out, want);
    if (want_status >= 0 && st != want_status) ok = 0;
    if (!ok) { g6_fails++; log_fail6(name, out); }
}
static void expect6_contains(const char *name, const char *cmd, const char *needle, int want_status) {
    char out[256];
    int st = 0;
    g6_checks++;
    if (run_cmd(cmd, out, sizeof(out), &st) != 0) {
        g6_fails++; log_fail6(name, "<spawn>"); return;
    }
    int ok = contains(out, needle);
    if (want_status >= 0 && st != want_status) ok = 0;
    if (!ok) { g6_fails++; log_fail6(name, out); }
}

static void run_follow_test(const char *name, const char *args) {
    char out[256];
    int st = 0;
    g6_checks++;
    (void)run_cmd("echo first > /tmp/wbox_f", out, sizeof(out), &st);
    int pfd[2];
    if (u_pipe(pfd) != 0) { g6_fails++; log_fail6(name, "<pipe>"); return; }
    int nullfd = (int)u_open("/dev/null", O_RDONLY);
    int fds[3] = { nullfd, pfd[1], pfd[1] };
    long pid = u_spawn_child_fds("/bin/tail", args, fds);
    (void)u_close(pfd[1]);
    (void)u_close(nullfd);
    if (pid < 0) { (void)u_close(pfd[0]); g6_fails++; log_fail6(name, "<spawn>");
                   (void)u_fs_unlink("/tmp/wbox_f"); return; }
    u_sleep_ms(140);
    (void)run_cmd("echo second >> /tmp/wbox_f", out, sizeof(out), &st);
    u_sleep_ms(180);
    (void)u_kill(pid, SIGKILL);
    int wst = 0; long wr;
    while ((wr = u_waitpid(pid, &wst, 0)) == 0) u_sleep_ms(1);
    int n = 0;
    for (;;) {
        long r = u_read_fd(pfd[0], out + n, (unsigned long)(sizeof(out) - 1 - n));
        if (r <= 0) break;
        n += (int)r;
    }
    out[n] = 0;
    (void)u_close(pfd[0]);
    (void)u_fs_unlink("/tmp/wbox_f");
    if (!contains(out, "first") || !contains(out, "second")) {
        g6_fails++; log_fail6(name, out);
    }
}

void _start(void) __attribute__((section(".text.start")));
void _start(void) {
    g_cfd = u_open("/dev/console", O_WRONLY);

    expect("pipe", "echo a | cat", "a\n", 0);
    expect("pipe3", "echo hi | cat | cat", "hi\n", 0);
    expect("redir_out", "echo x > /tmp/out; cat /tmp/out", "x\n", 0);
    expect("redir_append", "echo x > /tmp/out; echo y >> /tmp/out; cat /tmp/out", "x\ny\n", 0);
    expect("redir_in", "echo q > /tmp/in; cat < /tmp/in", "q\n", 0);
    expect("pipe_redir", "echo a | cat > /tmp/pipeout; cat /tmp/pipeout", "a\n", 0);
    expect("and", "true && echo ok", "ok\n", 0);
    expect("or", "false || echo fallback", "fallback\n", 0);
    expect("seq", "echo one; echo two", "one\ntwo\n", 0);
    expect("short_circuit", "echo 1 && false || echo 2", "1\n2\n", 0);
    expect("env_export", "export FOO=bar; echo $FOO", "bar\n", 0);
    expect("env_assign", "FOO=local; echo $FOO", "local\n", 0);
    expect("env_unset", "echo $UNSET", "\n", 0);
    expect("status", "false; echo $?", "1\n", 0);
    expect("status_true", "true; echo $?", "0\n", 0);
    expect("quote", "echo \"a b\" 'c d'", "a b c d\n", 0);
    expect("glob", "echo /boot/i3*", "/boot/i3.conf\n", 0);
    expect("glob_nomatch", "echo no-match-*", "no-match-*\n", 0);
    expect("exit_false", "false", "", 1);
    expect("exit_true", "true", "", 0);
    expect_contains("stateful_reject", "export X=y | cat", "desteklenmez");
    expect_contains_st("missing_pipe_rhs", "echo hi | no_such_cmd_xyz", "bulunamadi", 127);
    expect_contains_st("missing_pipe_lhs", "no_such_cmd_xyz | cat", "bulunamadi", 127);
    expect("after_pipe_missing", "no_such_cmd_xyz | cat; echo alive",
           "wsh64: komut bulunamadi: no_such_cmd_xyz\nalive\n", 0);

    if (g_fails == 0) clog("[SHELL3] PASS\n");
    else clog("[SHELL3] FAIL\n");
    (void)u_fs_unlink("/tmp/out");
    (void)u_fs_unlink("/tmp/in");
    (void)u_fs_unlink("/tmp/pipeout");

    expect4_contains("ext_ls", "/boot/apps/wls64 /", "boot", 0);
    expect4("ext_cat", "/boot/apps/wcat64 /etc/motd", "charOS 64-bit i3 masaustu\n", 0);
    expect4("ext_echo", "/boot/apps/wecho64 hi", "hi\n", 0);
    expect4("ext_pipe", "/boot/apps/wecho64 hi | /boot/apps/wcat64", "hi\n", 0);
    expect4("ext_grep", "/boot/apps/wgrep64 i3 /etc/motd", "charOS 64-bit i3 masaustu\n", 0);
    expect4_contains("ext_wc", "/boot/apps/wwc64 /etc/motd", "1 4 26", 0);
    expect4_contains("ext_ps", "/boot/apps/wps64", "PID", 0);
    expect4("ext_sleep", "/boot/apps/wsleep64 1", "", 0);
    expect4_contains("ext_kill_invalid", "/boot/apps/wkill64 999999", "signal failed", 1);
    expect4_contains("missing_cmd", "no_such_cmd_xyz", "bulunamadi", 127);
    expect4("after_missing", "echo alive", "alive\n", 0);
    if (g4_fails == 0) clog("[SHELL4] PASS\n");
    else clog("[SHELL4] FAIL\n");

    expect5("subst_simple", "echo $(echo x)", "x\n", 0);
    expect5("subst_multiword_literal", "echo $(printf 'a b')", "a b\n", 0);
    expect5("subst_quoted", "echo \"<$(echo hi)>\"", "<hi>\n", 0);
    expect5("subst_nested", "echo $(echo $(echo deep))", "deep\n", 0);
    expect5("subst_status_preserved", "false; echo $(echo x) $?", "x 1\n", 0);
    expect5("subst_in_pipe", "echo $(echo hi) | cat", "hi\n", 0);
    expect5("subst_glob_literal", "echo $(printf '*')", "*\n", 0);
    expect5("subst_split_unquoted", "echo $(printf 'a  b')", "a b\n", 0);
    expect5("subst_quoted_preserve", "echo \"$(printf 'a  b')\"", "a  b\n", 0);
    expect5("subst_abs_glob_literal", "echo $(echo '/boot/i3*')", "/boot/i3*\n", 0);
    expect5("subst_cap_setup1", "echo xxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxx > /tmp/bigsub", "", 0);
    expect5("subst_cap_setup2", "echo xxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxx >> /tmp/bigsub", "", 0);
    expect5("subst_cap_setup3", "echo xxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxx >> /tmp/bigsub", "", 0);
    expect5("subst_cap_127", "echo $(cat /tmp/bigsub) | /bin/wc", "1 3 128\n", 0);
    expect5_contains("subst_drain_pipe", "echo $(cat /boot/i3.conf) | /bin/wc", "1 ", 0);
    /* backtick, aritmetik, parametre genisletme ve alan bolme */
    expect5("backtick_simple", "echo `echo bt`", "bt\n", 0);
    expect5("backtick_quoted", "echo \"<`echo hi`>\"", "<hi>\n", 0);
    expect5("arith_basic", "echo $((1+2*3))", "7\n", 0);
    expect5("arith_paren", "echo $(((1+2)*3))", "9\n", 0);
    expect5("arith_divmod", "echo $((10/3)) $((10%3))", "3 1\n", 0);
    expect5("arith_var", "X=5; echo $((X*2+1))", "11\n", 0);
    expect5("arith_status", "false; echo $(($?+1))", "2\n", 0);
    expect5_contains("arith_divzero", "echo $((1/0))", "genisletme hatasi", 2);
    expect5("param_simple", "X=hello; echo ${X} ${#X}", "hello 5\n", 0);
    expect5("param_default", "echo ${Y:-def}", "def\n", 0);
    expect5("param_default_empty", "Y=; echo ${Y:-def}", "def\n", 0);
    expect5("param_dash_unset", "echo ${Y-x}", "x\n", 0);
    expect5("param_dash_empty", "Y=; echo \"<${Y-x}>\"", "<>\n", 0);
    expect5("param_assign", "echo ${Z:=set}; echo $Z", "set\nset\n", 0);
    expect5("param_plus", "X=hi; echo ${X:+yes}", "yes\n", 0);
    expect5_contains("param_err", "echo ${MISSING:?yok}", "parametre hatasi", 2);
    expect5("field_split_collapse", "V='a  b'; echo $V", "a b\n", 0);
    expect5("field_split_quoted", "V='a  b'; echo \"$V\"", "a  b\n", 0);
    expect5("field_split_trim", "V=' a b '; echo $V", "a b\n", 0);
    expect5("field_split_assign", "V='a  b'; W=$V; echo \"$W\"", "a  b\n", 0);
    /* IFS degiskeni: bos IFS bolmez, ozel karakterler ve bos alanlar */
    expect5("ifs_colon", "IFS=:; V='a:b'; echo $V", "a b\n", 0);
    expect5("ifs_empty_nosplit", "IFS=; V='a  b'; echo $V", "a  b\n", 0);
    expect5("ifs_empty_double", "IFS=:; V='a::b'; echo $V", "a  b\n", 0);
    expect5("ifs_trim_collapse", "IFS=' :'; V='  a :  b  '; echo $V", "a b\n", 0);
    expect5("ifs_leading_empty", "IFS=:; V=':a'; echo X $V", "X  a\n", 0);
    expect5("ifs_literal_source", "IFS=:; echo a:b", "a:b\n", 0);
    expect5("ifs_quoted_preserve", "IFS=:; V='a:b'; echo \"$V\"", "a:b\n", 0);
    expect5("ifs_trailing_ignored", "IFS=:; V='a:'; echo $V", "a\n", 0);
    expect5("ifs_restore_default", "V='a b'; IFS=:; echo $V; IFS=' '; echo $V", "a b\na b\n", 0);
    expect5("glob_subst_not_glob", "echo /boot/i3.con?$(printf '*')",
            "/boot/i3.con?*\n", 0);
    expect5("subshell_seq", "(echo a; echo b)", "a\nb\n", 0);
    expect5("subshell_pipe", "(echo a; echo b) | cat", "a\nb\n", 0);
    expect5("subshell_state_isolated", "export S=1; (export S=2; echo $S); echo $S", "2\n1\n", 0);
    expect5("subshell_cd_isolated", "cd /tmp; (cd /; pwd); pwd", "/\n/tmp\n", 0);
    expect5("subshell_redir", "(echo x) > /tmp/sub; cat /tmp/sub", "x\n", 0);
    expect5("subshell_status", "(false); echo $?", "1\n", 0);
    expect5_contains("ext_inherit_cwd", "cd /boot; /boot/apps/wls64", "i3.conf", 0);
    expect5("ext_relative_path_cwd", "cd /etc; /boot/apps/wcat64 motd",
            "charOS 64-bit i3 masaustu\n", 0);
    expect5("subshell_cd_ext_isolated",
            "cd /etc; /boot/apps/wcat64 motd; (cd /; pwd); /boot/apps/wcat64 motd",
            "charOS 64-bit i3 masaustu\n/\ncharOS 64-bit i3 masaustu\n", 0);
    expect5("glob_starstar_zero", "echo /boot/**/i3.conf", "/boot/i3.conf\n", 0);
    expect5("glob_starstar_one", "echo /boot/**/wsh64", "/boot/apps/wsh64\n", 0);
    expect5("glob_starstar_multi", "echo /boot/**/wls64 /boot/**/i3.conf",
            "/boot/apps/wls64 /boot/i3.conf\n", 0);
    expect5("glob_starstar_dir", "echo /boot/**/apps", "/boot/apps\n", 0);
    expect5("glob_starstar_hidden", "echo x > /tmp/.h; echo /tmp/**/.h", "/tmp/.h\n", 0);
    expect5("glob_starstar_nomatch", "echo /boot/**/nope", "/boot/**/nope\n", 0);
    expect5("glob_starstar_deep", "echo /etc/**/10-charos.conf",
            "/etc/i3/conf.d/10-charos.conf\n", 0);
    expect5_contains("bin_listing", "ls /bin", "ls", 0);
    expect5_contains("bin_wbox64_listing", "ls /bin", "wbox64", 0);
    expect5("bin_wbox64_alias", "/bin/wbox64 basename /a/b", "b\n", 0);
    expect5("bin_sh_c", "/bin/sh -c 'echo from-sh'", "from-sh\n", 0);
    expect5_contains("bin_ps_lookup", "ps", "PID", 0);
    expect5("bin_grep_lookup", "grep i3 /etc/motd", "charOS 64-bit i3 masaustu\n", 0);
    expect5_contains("bin_wc_lookup", "wc /etc/motd", "1 4 26", 0);
    expect5_contains("bin_missing", "/bin/no_such_tool", "bulunamadi", 127);
    expect5_contains("bin_missing_noslash", "no_such_tool_xyz", "bulunamadi", 127);
    expect5_contains("path_default", "echo $PATH", "/bin", 0);
    if (g5_fails == 0) clog("[SHELL5] PASS\n");
    else clog("[SHELL5] FAIL\n");
    (void)u_fs_unlink("/tmp/.h");
    (void)u_fs_unlink("/tmp/sub");
    (void)u_fs_unlink("/tmp/bigsub");

    /* cp -p mod koruma: wshtest C tarafinda 0600 kaynak hazirla, cp -p sonrasi u_stat dogrula */
    {
        char out[256]; int stt = 0;
        (void)run_cmd("echo mode > /tmp/wbc_m_src", out, sizeof(out), &stt);
        (void)u_fs_chmod("/tmp/wbc_m_src", 0600u);
        (void)run_cmd("cp -p /tmp/wbc_m_src /tmp/wbc_m_dst", out, sizeof(out), &stt);
        struct stat mst;
        g6_checks++;
        if (stt != 0 || u_stat("/tmp/wbc_m_dst", &mst) != 0 || (mst.st_mode & 0777u) != 0600u) {
            g6_fails++; log_fail6("box_cp_p_mode", out);
        }
        (void)u_fs_unlink("/tmp/wbc_m_src");
        (void)u_fs_unlink("/tmp/wbc_m_dst");
    }
    {
        char out[256]; int stt = 0;
        g6_checks++;
        (void)run_cmd("echo mt > /tmp/wbc_t_src", out, sizeof(out), &stt);
        (void)u_utime("/tmp/wbc_t_src", 123456789ULL);
        (void)run_cmd("cp -p /tmp/wbc_t_src /tmp/wbc_t_dst", out, sizeof(out), &stt);
        struct stat mst;
        if (stt != 0 || u_stat("/tmp/wbc_t_dst", &mst) != 0 ||
            mst.st_mtime != 123456789ULL) {
            g6_fails++; log_fail6("box_cp_p_time", out);
        }
        (void)u_fs_unlink("/tmp/wbc_t_src");
        (void)u_fs_unlink("/tmp/wbc_t_dst");
    }
    {
        char out[256]; int stt = 0;
        g6_checks++;
        (void)run_cmd("echo l > /tmp/wbl_t; cp -s /tmp/wbl_t /tmp/wbl_sl", out, sizeof(out), &stt);
        struct stat ls, ss;
        char lt[64];
        if (stt != 0 || u_lstat("/tmp/wbl_sl", &ls) != 0 || ls.st_type != 3 ||
            u_stat("/tmp/wbl_sl", &ss) != 0 || ss.st_type != 1 ||
            u_readlink("/tmp/wbl_sl", lt, sizeof(lt)) <= 0 || !str_eq(lt, "/tmp/wbl_t")) {
            g6_fails++; log_fail6("box_lstat_symlink", out);
        }
        (void)u_fs_unlink("/tmp/wbl_sl");
        (void)u_fs_unlink("/tmp/wbl_t");
    }
    {
        char out[256]; int stt = 0;
        g6_checks++;
        (void)run_cmd("echo at > /tmp/wbat_f; cp -s /tmp/wbat_f /tmp/wbat_sl", out, sizeof(out), &stt);
        int dfd = (int)u_open("/tmp", O_RDONLY | O_DIRECTORY);
        int wfd = (dfd >= 0) ? (int)u_openat(dfd, "wbat_g", O_WRONLY | O_CREAT | O_TRUNC, 0) : -1;
        int rok = 0;
        if (wfd >= 0) {
            (void)u_write_fd(wfd, "ok", 2);
            (void)u_close(wfd);
            int rfd = (int)u_openat(dfd, "wbat_g", O_RDONLY, 0);
            char rb[8];
            if (rfd >= 0) {
                long rn = u_read_fd(rfd, rb, sizeof(rb));
                (void)u_close(rfd);
                if (rn == 2 && rb[0] == 'o' && rb[1] == 'k') rok = 1;
            }
        }
        struct stat st;
        if (dfd < 0 || !rok || stt != 0 ||
            u_fstatat(dfd, "wbat_f", &st, 0) != 0 || st.st_type != 1 ||
            u_fstatat(dfd, "wbat_sl", &st, AT_SYMLINK_NOFOLLOW) != 0 || st.st_type != 3 ||
            u_fstatat(dfd, "wbat_sl", &st, 0) != 0 || st.st_type != 1 ||
            u_fstatat(AT_FDCWD, "/tmp/wbat_sl", &st, AT_SYMLINK_NOFOLLOW) != 0 ||
            st.st_type != 3) {
            g6_fails++; log_fail6("box_openat_fstatat", out);
        }
        if (dfd >= 0) (void)u_close(dfd);
        (void)u_fs_unlink("/tmp/wbat_f");
        (void)u_fs_unlink("/tmp/wbat_g");
        (void)u_fs_unlink("/tmp/wbat_sl");
    }
    {
        char out[256]; int stt = 0;
        g6_checks++;
        long fd = u_open("/tmp/wbz", O_WRONLY | O_CREAT | O_TRUNC);
        if (fd >= 0) {
            (void)u_write_fd((int)fd, "a\0b\0c\0", 6);
            (void)u_close((int)fd);
        }
        (void)run_cmd("head -z -n 2 /tmp/wbz | wc", out, sizeof(out), &stt);
        if (stt != 0 || !contains(out, "0 1 4")) {
            g6_fails++; log_fail6("box_head_zero", out);
        }
        (void)u_fs_unlink("/tmp/wbz");
    }
    expect6("box_touch_cat", "touch /tmp/wbox_a; cat /tmp/wbox_a", "", 0);
    expect6("box_cp", "echo hi > /tmp/wbox_a; cp /tmp/wbox_a /tmp/wbox_b; cat /tmp/wbox_b", "hi\n", 0);
    expect6("box_mv_rm", "mv /tmp/wbox_b /tmp/wbox_c; mv /tmp/wbox_c /tmp/wbox_d; rm /tmp/wbox_a; cat /tmp/wbox_d", "hi\n", 0);
    expect6("box_head_tail_setup", "echo one > /tmp/wbox_h; echo two >> /tmp/wbox_h; echo three >> /tmp/wbox_h", "", 0);
    expect6("box_head", "head -n 2 /tmp/wbox_h", "one\ntwo\n", 0);
    expect6("box_tail", "tail -n 1 /tmp/wbox_h", "three\n", 0);
    expect6("box_head2_setup", "echo alpha > /tmp/wbox_h2; echo beta >> /tmp/wbox_h2", "", 0);
    expect6("box_head_multi", "head -n 1 /tmp/wbox_h /tmp/wbox_h2",
            "==> /tmp/wbox_h <==\none\n\n==> /tmp/wbox_h2 <==\nalpha\n", 0);
    expect6("box_tail_multi", "tail -n 1 /tmp/wbox_h /tmp/wbox_h2",
            "==> /tmp/wbox_h <==\nthree\n\n==> /tmp/wbox_h2 <==\nbeta\n", 0);
    expect6("box_head_quiet", "head -q -n 1 /tmp/wbox_h /tmp/wbox_h2", "one\nalpha\n", 0);
    expect6("box_head_verbose", "head -v -n 1 /tmp/wbox_h", "==> /tmp/wbox_h <==\none\n", 0);
    expect6("box_head_bytes", "head -c 4 /tmp/wbox_h", "one\n", 0);
    expect6("box_tail_bytes", "tail -c 4 /tmp/wbox_h", "ree\n", 0);
    expect6("box_head_shorthand", "head -2 /tmp/wbox_h", "one\ntwo\n", 0);
    expect6("box_head_neg_lines", "head -n -1 /tmp/wbox_h", "one\ntwo\n", 0);
    expect6("box_tail_plus_lines", "tail -n +2 /tmp/wbox_h", "two\nthree\n", 0);
    expect6("box_tail_plus_bytes", "tail -c +2 /tmp/wbox_h", "ne\ntwo\nthree\n", 0);
    expect6("box_head_neg_bytes", "head -c -2 /tmp/wbox_h", "one\ntwo\nthre", 0);
    expect6("box_tail_sleep_opt", "tail -s 0.01 -n 1 /tmp/wbox_h", "three\n", 0);
    expect6("box_cp_b", "echo old > /tmp/wbb_d; echo new > /tmp/wbb_s; cp -b /tmp/wbb_s /tmp/wbb_d; cat /tmp/wbb_d; cat /tmp/wbb_d~; rm /tmp/wbb_d /tmp/wbb_d~ /tmp/wbb_s", "new\nold\n", 0);
    expect6("box_cp_preserve_long", "echo pl > /tmp/wbb_a; cp --preserve=mode /tmp/wbb_a /tmp/wbb_b; cat /tmp/wbb_b; rm /tmp/wbb_a /tmp/wbb_b", "pl\n", 0);
    expect6_contains("box_head_badopt", "head -Z /tmp/wbox_h", "desteklenmez", 2);
    expect6_contains("box_head_missing_multi", "head -n 1 /tmp/wbox_h /tmp/no_such_h", "okunamadi", 1);
    /* cp -r / -i / coklu kaynak / find -L (sembolik bag yok: no-op) */
    expect6("box_cp_r", "mkdir -p /tmp/wboxr/a; echo one > /tmp/wboxr/a/1; echo two > /tmp/wboxr/2; cp -r /tmp/wboxr /tmp/wboxr2; cat /tmp/wboxr2/a/1; cat /tmp/wboxr2/2; rm -r /tmp/wboxr /tmp/wboxr2", "one\ntwo\n", 0);
    expect6("box_cp_i_skip", "echo old > /tmp/wboxi; echo new > /tmp/wboxn; cp -i /tmp/wboxn /tmp/wboxi < /dev/null; cat /tmp/wboxi; rm /tmp/wboxi /tmp/wboxn", "wbox64: overwrite /tmp/wboxi? old\n", 0);
    expect6("box_cp_multi", "mkdir /tmp/wboxmd; echo a > /tmp/wboxf1; echo b > /tmp/wboxf2; cp /tmp/wboxf1 /tmp/wboxf2 /tmp/wboxmd; cat /tmp/wboxmd/wboxf1 /tmp/wboxmd/wboxf2; rm -r /tmp/wboxmd /tmp/wboxf1 /tmp/wboxf2", "a\nb\n", 0);
    expect6("box_cp_r_nodir", "mkdir /tmp/wboxr; cp /tmp/wboxr /tmp/wboxx; echo $?; rm -r /tmp/wboxr", "wbox64: cp: /tmp/wboxr bir dizin (-r gerekli)\n1\n", 0);
    expect6_contains("box_cp_badopt", "cp -z /tmp/wbox_h /tmp/x", "desteklenmez", 2);
    expect6("box_find_follow", "find -L /tmp -name wbox_h", "/tmp/wbox_h\n", 0);
    /* find: maxdepth, coklu kok, -exec ({} ikamesi, varsayilan print kapanir) */
    expect6("box_find_tree_setup", "mkdir -p /tmp/wbf/sub; echo a > /tmp/wbf/a; echo b > /tmp/wbf/sub/b", "", 0);
    expect6("box_find_max0", "find /tmp/wbf -maxdepth 0", "/tmp/wbf\n", 0);
    expect6("box_find_max1", "find /tmp/wbf -maxdepth 1 -type d", "/tmp/wbf\n/tmp/wbf/sub\n", 0);
    expect6("box_find_multiroot", "find /tmp/wbf/sub /tmp/wbf/a -type f", "/tmp/wbf/sub/b\n/tmp/wbf/a\n", 0);
    expect6("box_find_exec", "find /tmp/wbf -name a -exec echo FOUND {} \\;", "FOUND /tmp/wbf/a\n", 0);
    expect6("box_find_exec2", "find /tmp/wbf -name b -type f -exec echo X {} \\;", "X /tmp/wbf/sub/b\n", 0);
    expect6_contains("box_find_baddepth", "find /tmp/wbf -maxdepth 9", "gecersiz derinlik", 2);
    expect6_contains("box_find_exec_semi", "find /tmp/wbf -exec echo hi", "gerekli", 2);
    expect6("box_find_print0", "find /tmp/wbf -name a -print0 | wc", "0 1 11\n", 0);
    expect6("box_find_regex", "find /tmp/wbf -regex '.*/sub.*'", "/tmp/wbf/sub\n/tmp/wbf/sub/b\n", 0);
    expect6("box_find_delete", "find /tmp/wbf -name b -delete; ls /tmp/wbf/sub/b", "ls: cannot open /tmp/wbf/sub/b\n", 1);
    expect6("box_find_print", "find /tmp/wbf -name a -print", "/tmp/wbf/a\n", 0);
    expect6("box_find_printf", "find /tmp/wbf -name a -printf '%p:%s:%y\\n'", "/tmp/wbf/a:2:f\n", 0);
    expect6("box_find_fprint", "find /tmp/wbf -name a -fprint /tmp/wbf_out; cat /tmp/wbf_out; rm /tmp/wbf_out", "/tmp/wbf/a\n", 0);
    expect6("box_find_exec_plus", "find /tmp/wbf -name a -exec echo P {} +", "P /tmp/wbf/a\n", 0);
    expect6("box_find_tree_cleanup", "rm -r /tmp/wbf", "", 0);
    /* cp -p/-a/-n/-u, mv -i/-f, rm -i */
    expect6("box_cp_n", "echo old > /tmp/wbc_d; echo new > /tmp/wbc_s; cp -n /tmp/wbc_s /tmp/wbc_d; cat /tmp/wbc_d; rm /tmp/wbc_d /tmp/wbc_s", "old\n", 0);
    expect6("box_cp_u", "echo old > /tmp/wbc_d; sleep 20; echo new > /tmp/wbc_s; cp -u /tmp/wbc_s /tmp/wbc_d; cat /tmp/wbc_d; rm /tmp/wbc_d /tmp/wbc_s", "new\n", 0);
    expect6("box_cp_u_skip", "echo old > /tmp/wbc_s; sleep 20; echo new > /tmp/wbc_d; cp -u /tmp/wbc_s /tmp/wbc_d; cat /tmp/wbc_d; rm /tmp/wbc_d /tmp/wbc_s", "new\n", 0);
    expect6("box_cp_a", "mkdir -p /tmp/wba/src; echo aa > /tmp/wba/src/f; cp -a /tmp/wba/src /tmp/wba/dst; cat /tmp/wba/dst/f; rm -r /tmp/wba", "aa\n", 0);
    expect6("box_mv_i_skip", "echo old > /tmp/wbm_d; echo new > /tmp/wbm_s; mv -i /tmp/wbm_s /tmp/wbm_d < /dev/null; echo $?; cat /tmp/wbm_d; cat /tmp/wbm_s; rm /tmp/wbm_d /tmp/wbm_s", "wbox64: overwrite /tmp/wbm_d? 0\nold\nnew\n", 0);
    expect6("box_mv_f", "echo old > /tmp/wbm_d; echo new > /tmp/wbm_s; mv -f /tmp/wbm_s /tmp/wbm_d; cat /tmp/wbm_d; ls /tmp/wbm_s", "new\nls: cannot open /tmp/wbm_s\n", 1);
    expect6("box_rm_i_skip", "echo old > /tmp/wbr_i; rm -i /tmp/wbr_i < /dev/null; echo $?; cat /tmp/wbr_i; rm /tmp/wbr_i", "wbox64: remove /tmp/wbr_i? 0\nold\n", 0);
    expect6_contains("box_find", "find /tmp", "/tmp/wbox_h", 0);
    expect6_contains("box_find_root", "find /tmp", "/tmp\n", 0);
    expect6("box_pwd", "pwd", "/\n", 0);
    expect6("box_basename", "basename /a/b/c", "c\n", 0);
    expect6("box_dirname", "dirname /a/b/c", "/a/b\n", 0);
    expect6("box_true_false", "true; echo $?; false; echo $?", "0\n1\n", 0);
    expect6("box_mkdir_rmdir", "mkdir /tmp/wboxdir; rmdir /tmp/wboxdir", "", 0);
    expect6("box_sub_tree", "mkdir /tmp/wboxdir; echo hi > /tmp/wboxdir/f; cat /tmp/wboxdir/f; cp /tmp/wboxdir/f /tmp/wboxdir/g; cat /tmp/wboxdir/g; rm -r /tmp/wboxdir", "hi\nhi\n", 0);
    expect6("box_mkdir_p", "mkdir -p /tmp/wboxa/wboxb; echo deep > /tmp/wboxa/wboxb/f; cat /tmp/wboxa/wboxb/f; rm -r /tmp/wboxa", "deep\n", 0);
    expect6("box_find_nested", "mkdir -p /tmp/wboxa/wboxb; echo x > /tmp/wboxa/wboxb/f; find /tmp/wboxa -name f; find /tmp/wboxa -type d; rm -r /tmp/wboxa", "/tmp/wboxa/wboxb/f\n/tmp/wboxa\n/tmp/wboxa/wboxb\n", 0);
    expect6("box_rmdir_nonempty", "mkdir /tmp/wboxdir; echo x > /tmp/wboxdir/f; rmdir /tmp/wboxdir; echo $?; rm -r /tmp/wboxdir", "wbox64: rmdir: /tmp/wboxdir kaldirilamadi\n1\n", 0);
    expect6("box_find_name", "find /tmp -name wbox_h", "/tmp/wbox_h\n", 0);
    expect6("box_find_type_dirs", "find /boot -type d", "/boot\n/boot/apps\n", 0);
    expect6("box_rm_force_missing", "rm -f /tmp/no_such_wbox; echo $?", "0\n", 0);
    expect6_contains("box_rmr_missing", "rm -r /tmp/no_such_wbox_dir", "silinemedi", 1);
    run_follow_test("box_tail_follow", "tail -f /tmp/wbox_f");
    run_follow_test("box_head_follow", "head -n 1 -f /tmp/wbox_f");
    /* cp -l/-s, ln, readlink, sabit bag paylasimi/silme sonrasi yasam */
    expect6("box_cp_l_share", "echo one > /tmp/wbl_a; cp -l /tmp/wbl_a /tmp/wbl_b; echo two > /tmp/wbl_a; cat /tmp/wbl_b; rm /tmp/wbl_a /tmp/wbl_b", "two\n", 0);
    expect6("box_cp_l_unlink", "echo keep > /tmp/wbl_a; cp -l /tmp/wbl_a /tmp/wbl_b; rm /tmp/wbl_a; cat /tmp/wbl_b; rm /tmp/wbl_b", "keep\n", 0);
    expect6("box_cp_s_readlink", "echo sym > /tmp/wbs_a; cp -s /tmp/wbs_a /tmp/wbs_b; readlink /tmp/wbs_b; cat /tmp/wbs_b; rm /tmp/wbs_a /tmp/wbs_b", "/tmp/wbs_a\nsym\n", 0);
    expect6("box_cp_s_ln", "ln -s /tmp/wbs_a /tmp/wbs_c; readlink /tmp/wbs_c", "/tmp/wbs_a\n", 0);
    expect6("box_cp_a_symlink", "echo a > /tmp/wbs_a; cp -s /tmp/wbs_a /tmp/wbs_b; cp -a /tmp/wbs_b /tmp/wbs_c; readlink /tmp/wbs_c; cat /tmp/wbs_c; rm /tmp/wbs_a /tmp/wbs_b /tmp/wbs_c", "/tmp/wbs_a\na\n", 0);
    expect6("box_symlink_dir", "mkdir -p /tmp/wbs_dir; echo d > /tmp/wbs_dir/f; ln -s /tmp/wbs_dir /tmp/wbs_dlink; cat /tmp/wbs_dlink/f; rm /tmp/wbs_dlink; rm -r /tmp/wbs_dir", "d\n", 0);
    expect6("box_readlink_nonlink", "echo x > /tmp/wbr_plain; readlink /tmp/wbr_plain; echo $?; rm /tmp/wbr_plain", "wbox64: readlink: /tmp/wbr_plain sembolik bag degil\n1\n", 0);
    /* RAM /tmp 8 dosya kapasiteli; sonraki testlere (wjobtest64) yer kalsin. */
    (void)u_fs_unlink("/tmp/wbox_a");
    (void)u_fs_unlink("/tmp/wbox_b");
    (void)u_fs_unlink("/tmp/wbox_c");
    (void)u_fs_unlink("/tmp/wbox_d");
    (void)u_fs_unlink("/tmp/wbox_h");
    (void)u_fs_unlink("/tmp/wbox_h2");
    (void)u_fs_unlink("/tmp/wboxx");
    (void)u_fs_unlink("/tmp/bigsub");
    if (g6_fails == 0) clog("[SHELL6] PASS\n");
    else clog("[SHELL6] FAIL\n");
    if (g_cfd >= 0) (void)u_close((int)g_cfd);
    u_exit((g_fails || g4_fails || g5_fails || g6_fails) ? 1 : 0);
}

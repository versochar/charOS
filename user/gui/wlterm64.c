/* charOS i3 terminal istemcisi (wlterm64): satir duzenleme, basit kabuk
 * komutlari (help/echo/clear/ls/cat/pwd/uname/pid/ticks/demo/term) ve
 * yalnizca degisen hucreyi guncelleyen hasar (damage) tabanli cizim. */
#include "user64/charos64.h"
#include "user64/wl64.h"
#include "font8x8.h"

#define TERM_SID       10u
#define TERM_MAX_COLS  240
#define TERM_MAX_ROWS  120
#define TERM_CW        8
#define TERM_CH        9
#define TERM_MX        4
#define TERM_MY        4
#define COL_BG         0x00101010u
#define COL_FG         0x00E0E0E0u
#define COL_CUR        0x0066FF66u
#define COL_ACCENT     0x004C7899u

static char g_grid[TERM_MAX_ROWS][TERM_MAX_COLS];
static int g_cols = 42, g_rows = 20;
static int g_row = 0, g_col = 0;
static char g_line[TERM_MAX_COLS + 1];
static int g_line_len = 0;
static int g_input_col0 = 8;
static char g_hist[8][TERM_MAX_COLS + 1];
static int g_hist_n = 0;
static int g_hist_pos = 0;
static char *g_cap_buf = 0;
static int g_cap_len = 0, g_cap_cap = 0;
static const char *g_stdin_data = 0;
struct term_job {
    int used;
    long pid;
    char cmd[40];
    int kind;        /* 0 = GUI uygulamasi, 1 = PTY harici surec */
    int master_fd, pty_idx;
    int state;       /* 0 running, 1 stopped, 2 done */
    int status;
    int interactive;
    int fg;
};
static struct term_job g_jobs[8];
static int g_fg_job = -1;

static const unsigned char *term_glyph(char c) {
    unsigned n = sizeof(wl_font8x8) / sizeof(wl_font8x8[0]);
    for (unsigned i = 0; i < n; i++) if (wl_font8x8[i].c == c) return wl_font8x8[i].r;
    return 0;
}

static void term_fill(u32 *pix, int w, int h, int x, int y, int rw, int rh, u32 c) {
    if (x < 0) { rw += x; x = 0; }
    if (y < 0) { rh += y; y = 0; }
    if (x + rw > w) rw = w - x;
    if (y + rh > h) rh = h - y;
    if (rw <= 0 || rh <= 0) return;
    for (int yy = y; yy < y + rh; yy++) {
        u32 *row = pix + yy * w;
        for (int xx = x; xx < x + rw; xx++) row[xx] = c;
    }
}

static void term_glyph_draw(u32 *pix, int w, int h, int gx, int gy, char ch, u32 col) {
    const unsigned char *rows = term_glyph(ch);
    if (!rows) rows = term_glyph('?');
    if (!rows) return;
    for (int yy = 0; yy < 8; yy++) {
        int py = gy + yy;
        if (py < 0 || py >= h) continue;
        for (int xx = 0; xx < 8; xx++) {
            int px = gx + xx;
            if (px < 0 || px >= w) continue;
            if (rows[yy] & (0x80u >> xx)) pix[py * w + px] = col;
        }
    }
}

static void term_draw_cell(u32 *pix, int w, int h, int r, int c) {
    if (r < 0 || r >= g_rows || c < 0 || c >= g_cols) return;
    int x = TERM_MX + c * TERM_CW;
    int y = TERM_MY + r * TERM_CH;
    term_fill(pix, w, h, x, y, TERM_CW, TERM_CH, COL_BG);
    char ch = g_grid[r][c];
    if (ch && ch != ' ') term_glyph_draw(pix, w, h, x, y, ch, COL_FG);
    if (r == g_row && c == g_col) {
        int cy = y + 7;
        for (int xx = 0; xx < TERM_CW - 1; xx++)
            if (x + xx >= 0 && x + xx < w && cy >= 0 && cy < h)
                pix[cy * w + x + xx] = COL_CUR;
    }
}

static void term_redraw_rect(u32 *pix, int w, int h, int x0, int y0, int rw, int rh) {
    if (rw <= 0 || rh <= 0) return;
    term_fill(pix, w, h, x0, y0, rw, rh, COL_BG);
    int c0 = (x0 - TERM_MX) / TERM_CW;
    if (c0 < 0) c0 = 0;
    int c1 = (x0 + rw - 1 - TERM_MX) / TERM_CW;
    if (c1 >= g_cols) c1 = g_cols - 1;
    int r0 = (y0 - TERM_MY) / TERM_CH;
    if (r0 < 0) r0 = 0;
    int r1 = (y0 + rh - 1 - TERM_MY) / TERM_CH;
    if (r1 >= g_rows) r1 = g_rows - 1;
    for (int r = r0; r <= r1; r++)
        for (int c = c0; c <= c1; c++)
            term_draw_cell(pix, w, h, r, c);
}

static void term_redraw_all(u32 *pix, int w, int h) {
    term_fill(pix, w, h, 0, 0, w, h, COL_BG);
    for (int r = 0; r < g_rows; r++)
        for (int c = 0; c < g_cols; c++)
            term_draw_cell(pix, w, h, r, c);
}

static void term_update_dims(int w, int h) {
    int c = (w - TERM_MX) / TERM_CW;
    int r = (h - TERM_MY) / TERM_CH;
    if (c < 1) c = 1;
    if (c > TERM_MAX_COLS) c = TERM_MAX_COLS;
    if (r < 1) r = 1;
    if (r > TERM_MAX_ROWS) r = TERM_MAX_ROWS;
    int old_rows = g_rows;
    if (r < old_rows) {
        int drop = 0;
        if (g_row >= r) drop = g_row - r + 1;
        if (drop > old_rows - r) drop = old_rows - r;
        if (drop > 0) {
            for (int rr = 0; rr < r; rr++)
                for (int cc = 0; cc < TERM_MAX_COLS; cc++)
                    g_grid[rr][cc] = g_grid[rr + drop][cc];
            g_row -= drop;
            if (g_row < 0) g_row = 0;
        }
        for (int rr = r; rr < old_rows; rr++)
            for (int cc = 0; cc < TERM_MAX_COLS; cc++)
                g_grid[rr][cc] = 0;
    } else if (r > old_rows) {
        for (int rr = old_rows; rr < r; rr++)
            for (int cc = 0; cc < TERM_MAX_COLS; cc++)
                g_grid[rr][cc] = 0;
    }
    g_cols = c;
    g_rows = r;
    if (g_row >= g_rows) g_row = g_rows - 1;
    if (g_col >= g_cols) g_col = g_cols - 1;
}

static int term_newline(void) {
    g_col = 0;
    g_row++;
    if (g_row >= g_rows) {
        for (int r = 1; r < g_rows; r++)
            for (int c = 0; c < g_cols; c++)
                g_grid[r - 1][c] = g_grid[r][c];
        for (int c = 0; c < g_cols; c++) g_grid[g_rows - 1][c] = 0;
        g_row = g_rows - 1;
        return 1;
    }
    return 0;
}

static void term_putc(char ch) {
    if (g_cap_buf) {
        if (g_cap_len < g_cap_cap - 1) g_cap_buf[g_cap_len++] = ch;
        return;
    }
    if (ch == '\n' || ch == '\r') { (void)term_newline(); return; }
    if (ch == '\b') {
        if (g_col > 0) {
            g_col--;
            g_grid[g_row][g_col] = ' ';
        }
        return;
    }
    if (ch < 32) return;
    if ((unsigned char)ch > 126 && (unsigned char)ch < 0x80) return;
    if (!term_glyph(ch)) return;
    if (g_col >= g_cols) (void)term_newline();
    g_grid[g_row][g_col++] = ch;
}

static void term_puts(const char *s) {
    while (*s) term_putc(*s++);
}

static void term_prompt(void) {
    const char *p = "charOS> ";
    if (g_col + 8 >= g_cols) (void)term_newline();
    for (int i = 0; p[i]; i++) g_grid[g_row][g_col++] = p[i];
    g_input_col0 = g_col;
}

static int str_eq(const char *a, const char *b) {
    while (*a && *b) { if (*a != *b) return 0; a++; b++; }
    return *a == 0 && *b == 0;
}
static const char *skip_spaces(const char *s) {
    while (*s == ' ' || *s == '\t') s++;
    return s;
}

static void cmd_ls(const char *arg) {
    const char *path = arg[0] ? arg : "/";
    long fd = u_open(path, O_RDONLY | O_DIRECTORY);
    if (fd < 0) fd = u_open(path, O_RDONLY);
    if (fd < 0) {
        term_puts("ls: cannot open ");
        term_puts(path);
        term_putc('\n');
        return;
    }
    char name[128];
    int count = 0;
    for (;;) {
        long r = u_readdir((int)fd, name, sizeof(name));
        if (r <= 0) break;
        term_puts(name);
        term_puts("  ");
        count++;
        if (count > 200) break;
    }
    if (count == 0) term_puts("(empty)");
    term_putc('\n');
    (void)u_close((int)fd);
}

static void cmd_cat(const char *arg) {
    if (!arg[0]) {
        if (g_stdin_data) {
            term_puts(g_stdin_data);
            int n = 0; while (g_stdin_data[n]) n++;
            if (n == 0 || g_stdin_data[n - 1] != '\n') term_putc('\n');
        } else term_puts("usage: cat <file>\n");
        return;
    }
    long fd = u_open(arg, O_RDONLY);
    if (fd < 0) {
        term_puts("cat: cannot open ");
        term_puts(arg);
        term_putc('\n');
        return;
    }
    char buf[256];
    int total = 0;
    for (;;) {
        long n = u_pread((int)fd, buf, sizeof(buf) - 1);
        if (n <= 0) break;
        for (long i = 0; i < n && total < 8192; i++) {
            char ch = buf[i];
            if (ch == '\t') term_puts("    ");
            else if (ch == '\r') { }
            else if (ch >= 32 || ch == '\n') term_putc(ch);
            total++;
        }
        if (total >= 8192) { term_puts("\n...\n"); break; }
    }
    if (total == 0 || g_col != 0) term_putc('\n');
    (void)u_close((int)fd);
}

/* WL_EV_CONFIGURE: yeni shm yuzeyi olustur, boyutlari guncelle. */
static void term_apply_configure(int conn, int nw, int nh,
                                 int *cur_w, int *cur_h,
                                 u32 *shm_id, u32 **pix) {
    if (nw < 32 || nh < 24 || nw > 1920 || nh > 1080) return;
    if (nw == *cur_w && nh == *cur_h) return;
    u32 nshm = 0, nva = 0;
    if (wl64_shm_create_map((u32)nw, (u32)nh, &nshm, &nva) != 0) return;
    u32 *np = (u32 *)(unsigned long)nva;
    int old_w = *cur_w, old_h = *cur_h;
    u32 *old_pix = *pix;
    *cur_w = nw; *cur_h = nh;
    term_update_dims(nw, nh);
    term_redraw_all(np, nw, nh);
    if (wl64_surface_create(conn, TERM_SID, nshm, (u32)nw, (u32)nh) == 0) {
        wl64_surface_commit(conn, TERM_SID);
        u32 old_shm = *shm_id;
        *shm_id = nshm; *pix = np;
        (void)u_shm_unmap((int)old_shm);
        (void)u_shm_destroy((int)old_shm);
    } else {
        *cur_w = old_w; *cur_h = old_h; *pix = old_pix;
        term_update_dims(old_w, old_h);
        (void)u_shm_unmap((int)nshm);
        (void)u_shm_destroy((int)nshm);
    }
}

/* i3-msg IPC: compositora WL_OP_I3_MSG gonder, WL_EV_I3_REPLY parcalarini topla. */
static void term_handle_i3_event(int conn, struct wl64_msg *r,
                                 int *cur_w, int *cur_h,
                                 u32 *shm_id, u32 **pix);
static void term_i3_msg(int conn, const char *arg, int *cur_w, int *cur_h,
                        u32 *shm_id, u32 **pix) {
    const char *s = skip_spaces(arg);
    if (!*s) { term_puts("usage: i3-msg <komut>\n"); return; }
    if (wl64_i3_send(conn, 1u, s) < 0) {
        term_puts("i3-msg: IPC gonderilemedi\n");
        return;
    }
    static char reply[16384];
    int total = -1, got = 0;
    long start = u_getticks();
    while (u_getticks() - start < 2000) {
        struct wl64_msg r;
        int rr = wl64_recv_msg(conn, &r);
        if (rr == 1) {
            if (r.opcode == WL_EV_I3_REPLY) {
                int off = (int)r.a, tlen = (int)r.b, clen = (int)r.c;
                if (tlen < 0) tlen = 0;
                if (tlen > (int)sizeof(reply) - 1) tlen = (int)sizeof(reply) - 1;
                total = tlen;
                if (off >= 0 && off < (int)sizeof(reply) - 1) {
                    int n = clen;
                    if (n < 0) n = 0;
                    if (off + n > (int)sizeof(reply) - 1) n = (int)sizeof(reply) - 1 - off;
                    for (int i = 0; i < n; i++) reply[off + i] = r.text[i];
                    if (off + n > got) got = off + n;
                }
                if (total <= 0 || got >= total) break;
            } else if (r.opcode == WL_EV_CONFIGURE) {
                term_apply_configure(conn, (int)r.a, (int)r.b,
                                     cur_w, cur_h, shm_id, pix);
            } else if (r.opcode == WL_EV_I3_EVENT) {
                term_handle_i3_event(conn, &r, cur_w, cur_h, shm_id, pix);
            } else if (r.opcode == WL_EV_CLOSE) {
                term_puts("i3-msg: baglanti kapandi\n");
                return;
            }
        } else if (rr < 0) {
            break;
        } else {
            u_sleep_ms(1);
        }
    }
    if (total < 0) { term_puts("i3-msg: yanit zaman asimi\n"); return; }
    if (total > got) total = got;
    reply[total] = 0;
    for (int i = 0; i < total; i++) {
        char ch = reply[i];
        if (ch == '\r') continue;
        if (ch == '\n') term_putc('\n');
        else if (ch >= 32) term_putc(ch);
    }
    if (total == 0 || reply[total - 1] != '\n') term_putc('\n');
}

static void term_full_flush(int conn, u32 *pix, int w, int h);

static void term_input_set(const char *str) {
    for (int c = g_input_col0; c < g_cols; c++) g_grid[g_row][c] = 0;
    g_col = g_input_col0;
    g_line_len = 0;
    while (str && str[g_line_len] && g_col < g_cols - 1 &&
           g_line_len < TERM_MAX_COLS) {
        g_line[g_line_len] = str[g_line_len];
        g_grid[g_row][g_col++] = str[g_line_len];
        g_line_len++;
    }
    g_line[g_line_len] = 0;
}
static void term_history_add(const char *line) {
    if (!line || !line[0]) return;
    int len = 0; while (line[len] && len < TERM_MAX_COLS) len++;
    if (g_hist_n < 8) {
        for (int i = 0; i < len; i++) g_hist[g_hist_n][i] = line[i];
        g_hist[g_hist_n][len] = 0;
        g_hist_n++;
    } else {
        for (int k = 1; k < 8; k++)
            for (int i = 0; i <= TERM_MAX_COLS; i++) g_hist[k - 1][i] = g_hist[k][i];
        for (int i = 0; i < len; i++) g_hist[7][i] = line[i];
        g_hist[7][len] = 0;
    }
    g_hist_pos = g_hist_n;
}
static void term_history_nav(int dir) {
    if (g_hist_n == 0) return;
    if (dir < 0) { if (g_hist_pos > 0) g_hist_pos--; }
    else { if (g_hist_pos < g_hist_n) g_hist_pos++; }
    if (g_hist_pos >= g_hist_n) term_input_set("");
    else term_input_set(g_hist[g_hist_pos]);
}
static int term_starts_with(const char *s, const char *p) {
    while (*p) { if (*s != *p) return 0; s++; p++; }
    return 1;
}
static void term_job_add(long pid, const char *cmd) {
    if (pid <= 0) return;
    int slot = -1;
    for (int i = 0; i < 8; i++) if (!g_jobs[i].used) { slot = i; break; }
    if (slot < 0) slot = 0;
    g_jobs[slot].used = 1;
    g_jobs[slot].pid = pid;
    g_jobs[slot].kind = 0;
    g_jobs[slot].master_fd = -1;
    g_jobs[slot].pty_idx = -1;
    g_jobs[slot].state = 0;
    g_jobs[slot].status = 0;
    g_jobs[slot].interactive = 0;
    g_jobs[slot].fg = 0;
    int i = 0;
    while (cmd && cmd[i] && i < 39) { g_jobs[slot].cmd[i] = cmd[i]; i++; }
    g_jobs[slot].cmd[i] = 0;
}
static int term_job_add_ex(long pid, const char *cmd, int kind,
                           int master_fd, int pty_idx, int interactive) {
    if (pid <= 0) return -1;
    int slot = -1;
    for (int i = 0; i < 8; i++) if (!g_jobs[i].used) { slot = i; break; }
    if (slot < 0) slot = 0;
    g_jobs[slot].used = 1;
    g_jobs[slot].pid = pid;
    g_jobs[slot].kind = kind;
    g_jobs[slot].master_fd = master_fd;
    g_jobs[slot].pty_idx = pty_idx;
    g_jobs[slot].state = 0;
    g_jobs[slot].status = 0;
    g_jobs[slot].interactive = interactive;
    g_jobs[slot].fg = (kind == 1);
    int i = 0;
    while (cmd && cmd[i] && i < 39) { g_jobs[slot].cmd[i] = cmd[i]; i++; }
    g_jobs[slot].cmd[i] = 0;
    return slot;
}
static int term_job_find_pid(long pid) {
    for (int i = 0; i < 8; i++)
        if (g_jobs[i].used && g_jobs[i].pid == pid) return i;
    return -1;
}
static void term_job_list(void) {
    int n = 0;
    for (int i = 0; i < 8; i++) {
        if (!g_jobs[i].used) continue;
        term_puts("[");
        u_print_dec((u64)i);
        term_puts("] pid=");
        u_print_dec((u64)g_jobs[i].pid);
        term_puts(g_jobs[i].kind == 1 ? " pty " : " gui ");
        if (g_jobs[i].kind == 1) {
            if (g_jobs[i].state == 1) term_puts("stopped ");
            else if (g_jobs[i].state == 2) term_puts("done ");
            else term_puts(g_jobs[i].fg ? "running* " : "running ");
        }
        term_puts(g_jobs[i].cmd);
        term_putc('\n');
        n++;
    }
    if (n == 0) term_puts("(aktif is yok)\n");
}
static int term_job_pump(void) {
    int changed = 0;
    for (int i = 0; i < 8; i++) {
        struct term_job *j = &g_jobs[i];
        if (!j->used || j->kind != 1) continue;
        if (j->master_fd >= 0) {
            char buf[256];
            for (;;) {
                long n = u_read_fd(j->master_fd, buf, sizeof(buf));
                if (n > 0) {
                    for (long k = 0; k < n; k++) {
                        char c = buf[k];
                        if (c == '\r') continue;
                        term_putc(c);
                    }
                    changed = 1;
                    if (n < (long)sizeof(buf)) break;
                } else break;
            }
        }
        if (j->state != 2) {
            int st = 0;
            long r = u_waitpid(j->pid, &st, WNOHANG | WUNTRACED);
            if (r == j->pid) {
                int sig = st & 0x7f;
                if (sig == 0x7f) {
                    if (j->state != 1) {
                        j->state = 1;
                        j->fg = 0;
                        if (g_fg_job == i) g_fg_job = -1;
                        term_puts("\n[");
                        u_print_dec((u64)i);
                        term_puts("] pid=");
                        u_print_dec((u64)j->pid);
                        term_puts(" stopped\n");
                        term_prompt();
                        changed = 1;
                    }
                } else {
                    j->state = 2;
                    j->status = (st >> 8) & 0xff;
                    j->fg = 0;
                    if (j->master_fd >= 0) { (void)u_close(j->master_fd); j->master_fd = -1; }
                    if (g_fg_job == i) g_fg_job = -1;
                    term_puts("\n[");
                    u_print_dec((u64)i);
                    term_puts("] pid=");
                    u_print_dec((u64)j->pid);
                    term_puts(" done\n");
                    term_prompt();
                    changed = 1;
                }
            }
        }
    }
    return changed;
}
static int term_pty_start(const char *cmd) {
    int master = (int)u_open("/dev/ptmx", O_RDWR | O_NONBLOCK);
    if (master < 0) { term_puts("pty: /dev/ptmx acilamadi\n"); return -1; }
    u32 ptn = 0;
    if (u_ioctl(master, TIOCGPTN, &ptn) != 0 || ptn >= 4) {
        term_puts("pty: TIOCGPTN basarisiz\n");
        (void)u_close(master);
        return -1;
    }
    int interactive = (cmd && cmd[0]) ? 0 : 1;
    struct termios_min t;
    for (int i = 0; i < (int)sizeof(t); i++) ((char *)&t)[i] = 0;
    t.c_cc[VINTR] = 3; t.c_cc[VQUIT] = 28; t.c_cc[VERASE] = 127;
    t.c_cc[VKILL] = 21; t.c_cc[VEOF] = 4; t.c_cc[VTIME] = 0;
    t.c_cc[VMIN] = 1; t.c_cc[VSWTC] = 0; t.c_cc[VSTART] = 17;
    t.c_cc[VSTOP] = 19; t.c_cc[VSUSP] = 26; t.c_cc[VEOL] = 0;
    t.c_cc[VREPRINT] = 18; t.c_cc[VDISCARD] = 0; t.c_cc[VWERASE] = 23;
    t.c_cc[VLNEXT] = 22; t.c_cc[VEOL2] = 0;
    t.iflag = IXON;
    t.oflag = 0; /* wlterm satir sonlarini kendisi yonetir */
    t.cflag = CREAD | CS8;
    t.lflag = ISIG | ICANON | (interactive ? (ECHO | ECHOE | ECHOK) : 0);
    (void)u_tcsetattr(master, TCSANOW, &t);
    struct winsize ws;
    ws.ws_row = (u16)g_rows; ws.ws_col = (u16)g_cols;
    ws.ws_xpixel = 0; ws.ws_ypixel = 0;
    (void)u_ioctl(master, TIOCSWINSZ, &ws);
    char spath[24];
    spath[0] = '/'; spath[1] = 'd'; spath[2] = 'e'; spath[3] = 'v';
    spath[4] = '/'; spath[5] = 'p'; spath[6] = 't'; spath[7] = 's';
    spath[8] = '/'; spath[9] = (char)('0' + (int)ptn); spath[10] = 0;
    int slave = (int)u_open(spath, O_RDWR | O_NONBLOCK);
    if (slave < 0) {
        term_puts("pty: slave acilamadi\n");
        (void)u_close(master);
        return -1;
    }
    char args[220];
    int ai = 0;
    if (!interactive) {
        args[ai++] = '-'; args[ai++] = 'c'; args[ai++] = ' ';
        int ci = 0;
        while (cmd[ci] && ai < 219) args[ai++] = cmd[ci++];
    }
    args[ai] = 0;
    long pid = u_spawn_pty("wsh64", args, slave);
    (void)u_close(slave);
    if (pid < 0) {
        term_puts("pty: wsh64 baslatilamadi\n");
        (void)u_close(master);
        return -1;
    }
    int slot = term_job_add_ex(pid, cmd && cmd[0] ? cmd : "wsh64", 1,
                               master, (int)ptn, interactive);
    if (slot >= 0) {
        g_fg_job = slot;
        term_puts("pty is baslatildi pid=");
        u_print_dec((u64)pid);
        term_putc('\n');
    }
    return (int)pid;
}
static int term_job_resolve(const char *arg) {
    while (*arg == ' ' || *arg == '\t') arg++;
    if (!*arg) {
        if (g_fg_job >= 0 && g_fg_job < 8 && g_jobs[g_fg_job].used) return g_fg_job;
        for (int i = 0; i < 8; i++)
            if (g_jobs[i].used && g_jobs[i].kind == 1 && g_jobs[i].state == 1) return i;
        for (int i = 0; i < 8; i++)
            if (g_jobs[i].used && g_jobs[i].kind == 1 && g_jobs[i].state == 0) return i;
        return -1;
    }
    if (*arg == '%') {
        arg++;
        int idx = 0;
        while (*arg >= '0' && *arg <= '9') idx = idx * 10 + (*arg++ - '0');
        idx = idx > 0 ? idx - 1 : 0;
        return (idx >= 0 && idx < 8 && g_jobs[idx].used) ? idx : -1;
    }
    long pid = 0;
    while (*arg >= '0' && *arg <= '9') pid = pid * 10 + (*arg++ - '0');
    return pid > 0 ? term_job_find_pid(pid) : -1;
}
static void term_job_fg(const char *arg) {
    int idx = term_job_resolve(arg);
    if (idx < 0 || g_jobs[idx].kind != 1) { term_puts("fg: pty isi yok\n"); return; }
    struct term_job *j = &g_jobs[idx];
    if (j->state == 2) { term_puts("fg: is bitmis\n"); return; }
    (void)u_kill(j->pid, SIGCONT);
    j->state = 0; j->fg = 1;
    if (g_fg_job >= 0 && g_fg_job < 8) g_jobs[g_fg_job].fg = 0;
    g_fg_job = idx;
    if (j->master_fd >= 0) {
        u32 pg = (u32)j->pid;
        (void)u_ioctl(j->master_fd, TIOCSPGRP, &pg);
    }
    term_puts("fg pid="); u_print_dec((u64)j->pid); term_putc('\n');
}
static void term_job_bg(const char *arg) {
    int idx = term_job_resolve(arg);
    if (idx < 0 || g_jobs[idx].kind != 1) { term_puts("bg: pty isi yok\n"); return; }
    struct term_job *j = &g_jobs[idx];
    if (j->state == 2) { term_puts("bg: is bitmis\n"); return; }
    (void)u_kill(j->pid, SIGCONT);
    j->state = 0; j->fg = 0;
    if (g_fg_job == idx) g_fg_job = -1;
    if (j->master_fd >= 0) {
        u32 pg = 0;
        (void)u_ioctl(j->master_fd, TIOCSPGRP, &pg);
    }
    term_puts("bg pid="); u_print_dec((u64)j->pid); term_putc('\n');
}
static void term_job_kill(const char *arg) {
    long pid = 0;
    while (*arg == ' ' || *arg == '\t') arg++;
    if (*arg == '%') {
        int idx = term_job_resolve(arg);
        if (idx >= 0) pid = g_jobs[idx].pid;
    } else {
        while (*arg >= '0' && *arg <= '9') { pid = pid * 10 + (*arg - '0'); arg++; }
    }
    if (pid <= 0) { term_puts("usage: kill <pid>|%n\n"); return; }
    long r = u_syscall3(SYS_KILL, pid, 9, 0);
    if (r == 0) {
        for (int i = 0; i < 8; i++)
            if (g_jobs[i].used && g_jobs[i].pid == pid) {
                g_jobs[i].state = 2;
                if (g_jobs[i].kind == 1 && g_jobs[i].master_fd >= 0) {
                    (void)u_close(g_jobs[i].master_fd);
                    g_jobs[i].master_fd = -1;
                }
                if (g_fg_job == i) g_fg_job = -1;
                g_jobs[i].used = 0;
            }
        term_puts("kill: sinyal gonderildi\n");
    } else term_puts("kill: pid bulunamadi\n");
}
static const char *const g_term_cmds[] = {
    "help", "echo", "clear", "ls", "cat", "pwd", "uname", "pid", "ticks",
    "demo", "term", "i3-msg", "exec", "sh", "run", "fg", "bg", "jobs",
    "kill", "history", "exit", 0
};
static int term_match_count(const char *prefix, int *first_idx) {
    int n = 0, first = -1;
    for (int i = 0; g_term_cmds[i]; i++) {
        if (term_starts_with(g_term_cmds[i], prefix)) {
            if (first < 0) first = i;
            n++;
        }
    }
    *first_idx = first;
    return n;
}
static void term_list_matches(const char *prefix, int first_idx) {
    term_putc('\n');
    for (int i = first_idx; g_term_cmds[i]; i++) {
        if (term_starts_with(g_term_cmds[i], prefix)) {
            term_puts(g_term_cmds[i]);
            term_puts("  ");
        }
    }
    term_putc('\n');
    term_prompt();
    for (int i = 0; i < g_line_len; i++) term_putc(g_line[i]);
}
static void term_complete(int conn, int *cur_w, int *cur_h, u32 **pix) {
    if (g_line_len == 0) {
        term_list_matches("", 0);
        return;
    }
    int sp = -1;
    for (int i = 0; i < g_line_len; i++) if (g_line[i] == ' ') { sp = i; break; }
    if (sp < 0) {
        int first = -1;
        int n = term_match_count(g_line, &first);
        if (n == 0) return;
        if (n == 1) {
            int len = 0; while (g_term_cmds[first][len]) len++;
            for (int i = g_line_len; i < len; i++) g_line[i] = g_term_cmds[first][i];
            g_line_len = len;
            g_line[g_line_len++] = ' ';
            g_line[g_line_len] = 0;
            term_input_set(g_line);
        } else {
            /* ortak onek */
            int common = 0;
            const char *firstp = g_term_cmds[first];
            for (int i = 0; firstp[i]; i++) {
                int ok = 1;
                for (int j = first; g_term_cmds[j]; j++) {
                    if (!term_starts_with(g_term_cmds[j], g_line)) continue;
                    if (g_term_cmds[j][i] != firstp[i]) { ok = 0; break; }
                }
                if (!ok) break;
                common++;
            }
            if (common > g_line_len) {
                for (int i = g_line_len; i < common; i++) g_line[i] = firstp[i];
                g_line_len = common;
                g_line[g_line_len] = 0;
                term_input_set(g_line);
            } else term_list_matches(g_line, first);
        }
    } else {
        /* dosya yolu tamamlama: cat/ls argumani */
        char cmd[24]; int ci = 0;
        while (ci < 23 && g_line[ci] && g_line[ci] != ' ') { cmd[ci] = g_line[ci]; ci++; }
        cmd[ci] = 0;
        if (!str_eq(cmd, "cat") && !str_eq(cmd, "ls")) return;
        int ai = sp + 1;
        while (ai < g_line_len && g_line[ai] == ' ') ai++;
        char pref[128]; int pi = 0;
        while (ai + pi < g_line_len && pi < 127) { pref[pi] = g_line[ai + pi]; pi++; }
        pref[pi] = 0;
        char dirpart[128], dirpath[160], base[64];
        int slash = -1;
        for (int i = 0; i < pi; i++) if (pref[i] == '/') slash = i;
        if (slash >= 0) {
            for (int i = 0; i <= slash && i < 127; i++) dirpart[i] = pref[i];
            dirpart[slash + 1] = 0;
            for (int i = 0; i < 63 && pref[slash + 1 + i]; i++) base[i] = pref[slash + 1 + i];
            base[(pi - slash - 1) < 63 ? (pi - slash - 1) : 63] = 0;
        } else {
            dirpart[0] = 0;
            int bl = pi < 63 ? pi : 63;
            for (int i = 0; i < bl; i++) base[i] = pref[i];
            base[bl] = 0;
        }
        if (dirpart[0] == '/') {
            int i = 0; while (dirpart[i] && i < 159) { dirpath[i] = dirpart[i]; i++; }
            dirpath[i] = 0;
        } else if (dirpart[0]) {
            char cwd[96];
            if (u_getcwd(cwd, sizeof(cwd)) <= 0) cwd[0] = 0;
            int n = 0;
            while (cwd[n] && n < 90) { dirpath[n] = cwd[n]; n++; }
            if (n == 0 || dirpath[n - 1] != '/') dirpath[n++] = '/';
            int j = 0; while (dirpart[j] && n < 159) dirpath[n++] = dirpart[j++];
            dirpath[n] = 0;
        } else {
            if (u_getcwd(dirpath, sizeof(dirpath)) <= 0) dirpath[0] = 0;
        }
        long fd = u_open(dirpath[0] ? dirpath : "/", O_RDONLY | O_DIRECTORY);
        if (fd < 0) return;
        char match[64]; int mcount = 0;
        char name[128];
        for (;;) {
            long r = u_readdir((int)fd, name, sizeof(name));
            if (r <= 0) break;
            if (term_starts_with(name, base)) {
                mcount++;
                int i = 0; while (name[i] && i < 63) { match[i] = name[i]; i++; }
                match[i] = 0;
            }
        }
        (void)u_close((int)fd);
        if (mcount == 1) {
            int nl = 0; while (match[nl]) nl++;
            /* argumani dirpart + match ile degistir */
            int dpl = 0; while (dirpart[dpl]) dpl++;
            int total = ai + dpl + nl;
            if (total < TERM_MAX_COLS) {
                for (int i = 0; i < dpl; i++) g_line[ai + i] = dirpart[i];
                for (int i = 0; i < nl; i++) g_line[ai + dpl + i] = match[i];
                g_line_len = ai + dpl + nl;
                g_line[g_line_len] = 0;
                term_input_set(g_line);
            }
        } else if (mcount > 1) {
            term_putc('\n');
            fd = u_open(dirpath[0] ? dirpath : "/", O_RDONLY | O_DIRECTORY);
            if (fd >= 0) {
                for (;;) {
                    long r = u_readdir((int)fd, name, sizeof(name));
                    if (r <= 0) break;
                    if (term_starts_with(name, base)) { term_puts(name); term_puts("  "); }
                }
                (void)u_close((int)fd);
            }
            term_putc('\n');
            term_prompt();
            for (int i = 0; i < g_line_len; i++) term_putc(g_line[i]);
        }
    }
    (void)conn; (void)cur_w; (void)cur_h; (void)pix;
}

static void term_exec_one(int conn, const char *line, int *cur_w, int *cur_h,
                          u32 *shm_id, u32 **pix, const char *stdin_data) {
    const char *s = skip_spaces(line);
    if (!*s) return;
    g_stdin_data = stdin_data;
    char cmd[32];
    int ci = 0;
    while (*s && *s != ' ' && *s != '\t' && ci < 31) cmd[ci++] = *s++;
    cmd[ci] = 0;
    const char *arg = skip_spaces(s);

    if (str_eq(cmd, "help")) {
        term_puts("charOS 64-bit kabuk komutlari:\n");
        term_puts("  help  echo  clear  ls [dir]  cat [file]  pwd\n");
        term_puts("  uname pid ticks history jobs kill <pid>\n");
        term_puts("  demo term exec <komut> i3-msg <komut>\n");
        term_puts("  sh [cmd] run [cmd] fg [pid] bg [pid]  (gercek PTY/is kontrolu)\n");
        term_puts("  pipe: echo abc | cat   gecmis: Up/Down  tamamlama: Tab\n");
        term_puts("i3: Super+Return terminal, Super+d launcher,\n");
        term_puts("    Super+m i3-msg, Super+Shift+m i3event, Super+1..0 ws\n");
    } else if (str_eq(cmd, "echo")) {
        term_puts(arg);
        term_putc('\n');
    } else if (str_eq(cmd, "clear")) {
        for (int r = 0; r < TERM_MAX_ROWS; r++)
            for (int c = 0; c < TERM_MAX_COLS; c++) g_grid[r][c] = 0;
        g_row = 0; g_col = 0;
    } else if (str_eq(cmd, "ls")) {
        cmd_ls(arg);
    } else if (str_eq(cmd, "cat")) {
        cmd_cat(arg);
    } else if (str_eq(cmd, "pwd")) {
        char cwd[128];
        if (u_getcwd(cwd, sizeof(cwd)) > 0) term_puts(cwd);
        else term_puts("?");
        term_putc('\n');
    } else if (str_eq(cmd, "uname")) {
        term_puts("charOS 64-bit (i3 4.25 uyarlamasi)\n");
    } else if (str_eq(cmd, "pid")) {
        u_print_dec((u64)u_getpid());
        term_putc('\n');
    } else if (str_eq(cmd, "ticks")) {
        u_print_dec((u64)u_getticks());
        term_puts(" ms\n");
    } else if (str_eq(cmd, "history")) {
        for (int i = 0; i < g_hist_n; i++) {
            u_print_dec((u64)i);
            term_puts("  ");
            term_puts(g_hist[i]);
            term_putc('\n');
        }
    } else if (str_eq(cmd, "jobs")) {
        term_job_list();
    } else if (str_eq(cmd, "kill")) {
        term_job_kill(arg);
    } else if (str_eq(cmd, "sh") || str_eq(cmd, "run")) {
        (void)term_pty_start(arg);
    } else if (str_eq(cmd, "fg")) {
        term_job_fg(arg);
    } else if (str_eq(cmd, "bg")) {
        term_job_bg(arg);
    } else if (str_eq(cmd, "exec")) {
        if (!arg[0]) { term_puts("usage: exec <komut>\n"); }
        else {
            long pid = u_gui_exec(arg);
            if (pid >= 0) {
                term_puts("baslatildi pid=");
                u_print_dec((u64)pid);
                term_putc('\n');
                term_job_add(pid, arg);
            } else term_puts("exec: baslatilamadi\n");
        }
    } else if (str_eq(cmd, "demo")) {
        long pid = u_gui_spawn(0);
        if (pid >= 0) { term_puts("demo istemcisi baslatildi\n"); term_job_add(pid, "demo"); }
        else term_puts("demo baslatilamadi\n");
    } else if (str_eq(cmd, "term")) {
        long pid = u_gui_spawn(1);
        if (pid >= 0) { term_puts("yeni terminal baslatildi\n"); term_job_add(pid, "term"); }
        else term_puts("terminal baslatilamadi\n");
    } else if (str_eq(cmd, "i3-msg")) {
        term_i3_msg(conn, arg, cur_w, cur_h, shm_id, pix);
    } else if (str_eq(cmd, "exit")) {
        term_puts("kapatmak icin Super+Shift+q kullanin\n");
    } else {
        term_puts("bilinmeyen komut: ");
        term_puts(cmd);
        term_puts(" (help deneyin)\n");
    }
    g_stdin_data = 0;
}

static void term_exec(int conn, const char *line, int *cur_w, int *cur_h,
                      u32 *shm_id, u32 **pix) {
    char work[TERM_MAX_COLS + 1];
    int wi = 0;
    while (line[wi] && wi < TERM_MAX_COLS) { work[wi] = line[wi]; wi++; }
    work[wi] = 0;
    while (wi > 0 && (work[wi - 1] == ' ' || work[wi - 1] == '\t')) work[--wi] = 0;
    if (wi > 0 && work[wi - 1] == '&') {
        work[--wi] = 0;
        while (wi > 0 && (work[wi - 1] == ' ' || work[wi - 1] == '\t')) work[--wi] = 0;
    }
    if (!work[0]) return;
    char buf1[1024], buf2[1024];
    char *in = 0, *cap = buf1, *nxt = buf2;
    int start = 0, inq = 0;
    for (int i = 0; ; i++) {
        char c = work[i];
        if (c == '"') inq = !inq;
        if ((c == '|' && !inq) || c == 0) {
            char seg[TERM_MAX_COLS + 1];
            int si = 0;
            for (int k = start; k < i && si < TERM_MAX_COLS; k++) seg[si++] = work[k];
            seg[si] = 0;
            const char *ss = skip_spaces(seg);
            if (*ss) {
                if (c == 0) {
                    term_exec_one(conn, ss, cur_w, cur_h, shm_id, pix, in);
                } else {
                    g_cap_buf = cap; g_cap_len = 0; g_cap_cap = 1024; cap[0] = 0;
                    term_exec_one(conn, ss, cur_w, cur_h, shm_id, pix, in);
                    g_cap_buf = 0;
                    cap[g_cap_len] = 0;
                    in = cap;
                    char *tmp = cap; cap = nxt; nxt = tmp;
                }
            }
            if (c == 0) break;
            start = i + 1;
        }
    }
}

static void term_damage_flush(int conn, u32 *pix, int w, int h,
                              int x, int y, int rw, int rh) {
    if (rw <= 0 || rh <= 0) return;
    term_redraw_rect(pix, w, h, x, y, rw, rh);
    wl64_surface_commit(conn, TERM_SID);
    wl64_surface_damage(conn, TERM_SID, x, y, (u32)rw, (u32)rh);
}

static void term_full_flush(int conn, u32 *pix, int w, int h) {
    term_redraw_all(pix, w, h);
    wl64_surface_commit(conn, TERM_SID);
    wl64_surface_damage(conn, TERM_SID, 0, 0, (u32)w, (u32)h);
}

/* i3 IPC olaylari: parcali WL_EV_I3_EVENT zarfini toplayip terminale yaz. */
static char g_ev_buf[2048];
static int g_ev_active = 0, g_ev_bit = 0, g_ev_seq = 0, g_ev_total = 0, g_ev_got = 0;
static const char *term_event_name(int bit) {
    switch (bit) {
    case 1: return "workspace";
    case 2: return "output";
    case 4: return "mode";
    case 8: return "window";
    case 16: return "binding";
    case 32: return "shutdown";
    case 64: return "tick";
    default: return "event";
    }
}
static void term_handle_i3_event(int conn, struct wl64_msg *r,
                                 int *cur_w, int *cur_h,
                                 u32 *shm_id, u32 **pix) {
    int bit = (int)r->object, seq = (int)r->d, off = (int)r->a;
    int total = (int)r->b, chunk = (int)r->c;
    if (!g_ev_active || bit != g_ev_bit || seq != g_ev_seq || off == 0) {
        g_ev_active = 1; g_ev_bit = bit; g_ev_seq = seq;
        g_ev_total = total; g_ev_got = 0;
        if (g_ev_total > (int)sizeof(g_ev_buf) - 1) g_ev_total = (int)sizeof(g_ev_buf) - 1;
    }
    if (off >= 0 && off < (int)sizeof(g_ev_buf) - 1) {
        int n = chunk;
        if (n < 0) n = 0;
        if (off + n > (int)sizeof(g_ev_buf) - 1) n = (int)sizeof(g_ev_buf) - 1 - off;
        for (int i = 0; i < n; i++) g_ev_buf[off + i] = r->text[i];
        if (off + n > g_ev_got) g_ev_got = off + n;
    }
    if (g_ev_total <= 0 || g_ev_got >= g_ev_total) {
        int n = g_ev_total;
        if (n > g_ev_got) n = g_ev_got;
        g_ev_buf[n] = 0;
        term_puts("i3-event ");
        term_puts(term_event_name(bit));
        term_puts(": ");
        for (int i = 0; i < n; i++) {
            char ch = g_ev_buf[i];
            if (ch == '\r') continue;
            if (ch == '\n') term_putc('\n');
            else if (ch >= 32) term_putc(ch);
        }
        if (n == 0 || g_ev_buf[n - 1] != '\n') term_putc('\n');
        g_ev_active = 0;
        (void)shm_id;
        term_full_flush(conn, *pix, *cur_w, *cur_h);
    }
}

static void term_key(int conn, u32 *pix, int w, int h, u32 code, int mods,
                     int *cur_w, int *cur_h, u32 *shm_id, u32 **pixp) {
    pix = *pixp;
    w = *cur_w;
    h = *cur_h;
    /* PTY on planda: tuslari slave'e ilet (Ctrl-C/Ctrl-Z is kontrolu) */
    if (g_fg_job >= 0 && g_fg_job < 8) {
        struct term_job *j = &g_jobs[g_fg_job];
        if (j->used && j->kind == 1 && j->state == 0 && j->fg && j->master_fd >= 0) {
            if (mods & U_MOD_CTRL) {
                if (code == 'c' || code == 'C') code = 3;
                else if (code == 'z' || code == 'Z') code = 26;
                else if (code == 'd' || code == 'D') code = 4;
                else if (code == 's' || code == 'S') code = 19;
                else if (code == 'q' || code == 'Q') code = 17;
            }
            if (code == 3 || code == 26 || code == 4 || code == 19 || code == 17) {
                char b = (char)code;
                (void)u_write_fd(j->master_fd, &b, 1);
                return;
            }
            if (j->interactive) {
                if (code == '\n' || code == '\r') {
                    char b = '\n'; (void)u_write_fd(j->master_fd, &b, 1); return;
                }
                if (code == '\b') {
                    char b = 127; /* PTY VERASE varsayilani */
                    (void)u_write_fd(j->master_fd, &b, 1); return;
                }
                if ((code >= 32 && code <= 126) || (code >= 0x80 && code <= 0x8B)) {
                    char b = (char)code; (void)u_write_fd(j->master_fd, &b, 1); return;
                }
            }
            return;
        }
    }
    if (code == U_KEY_UP) {
        term_history_nav(-1);
        term_full_flush(conn, pix, w, h);
        return;
    }
    if (code == U_KEY_DOWN) {
        term_history_nav(1);
        term_full_flush(conn, pix, w, h);
        return;
    }
    if (code == '\t') {
        term_complete(conn, cur_w, cur_h, pixp);
        pix = *pixp; w = *cur_w; h = *cur_h;
        term_full_flush(conn, pix, w, h);
        return;
    }
    if ((code >= 32 && code <= 126) || (code >= 0x80 && code <= 0x8B)) {
        char ch = (char)code;
        g_hist_pos = g_hist_n;
        if (g_line_len >= TERM_MAX_COLS) return;
        if (g_col >= g_cols - 1) {
            int sc = term_newline();
            g_grid[g_row][g_col] = ch;
            g_line[g_line_len++] = ch;
            g_col++;
            if (sc) term_full_flush(conn, pix, w, h);
            else term_full_flush(conn, pix, w, h);
            return;
        }
        int old_r = g_row, old_c = g_col;
        g_grid[g_row][g_col] = ch;
        g_line[g_line_len++] = ch;
        g_col++;
        int x = TERM_MX + old_c * TERM_CW;
        int y = TERM_MY + old_r * TERM_CH;
        term_damage_flush(conn, pix, w, h, x, y, 2 * TERM_CW, TERM_CH);
        return;
    }
    if (code == '\b') {
        if (g_line_len <= 0) return;
        g_hist_pos = g_hist_n;
        g_line_len--;
        int old_c = g_col;
        if (g_col > 0) {
            g_col--;
            g_grid[g_row][g_col] = ' ';
        }
        int x = TERM_MX + ((g_col < old_c ? g_col : old_c)) * TERM_CW;
        int y = TERM_MY + g_row * TERM_CH;
        term_damage_flush(conn, pix, w, h, x, y, 2 * TERM_CW, TERM_CH);
        return;
    }
    if (code == '\n' || code == '\r') {
        g_line[g_line_len] = 0;
        if (g_line_len > 0) term_history_add(g_line);
        (void)term_newline();
        if (g_line_len > 0)
            term_exec(conn, g_line, cur_w, cur_h, shm_id, pixp);
        g_line_len = 0;
        g_line[0] = 0;
        g_hist_pos = g_hist_n;
        pix = *pixp;
        w = *cur_w;
        h = *cur_h;
        term_prompt();
        term_full_flush(conn, pix, w, h);
        return;
    }
}

void _start(void) __attribute__((section(".text.start")));
void _start(void) {
    long conn = -1;
    for (int tries = 0; tries < 200 && conn < 0; tries++) {
        conn = wl64_connect();
        if (conn < 0) u_sleep_ms(5);
    }
    if (conn < 0) {
        u_puts("[WL64] term connect fail\n");
        u_exit(2);
    }
    for (int r = 0; r < TERM_MAX_ROWS; r++)
        for (int c = 0; c < TERM_MAX_COLS; c++) g_grid[r][c] = 0;
    g_row = 0; g_col = 0;
    term_puts("charOS 64-bit i3 desktop - 'help' yazin\n");
    term_prompt();
    g_line_len = 0;

    int cur_w = 360, cur_h = 200;
    g_cols = 42; g_rows = 20;
    u32 shm_id = 0, va = 0;
    if (wl64_shm_create_map((u32)cur_w, (u32)cur_h, &shm_id, &va) < 0) {
        u_puts("[WL64] term shm fail\n");
        u_exit(3);
    }
    u32 *pix = (u32 *)(unsigned long)va;
    term_redraw_all(pix, cur_w, cur_h);
    if (wl64_surface_create((int)conn, TERM_SID, shm_id, (u32)cur_w, (u32)cur_h) < 0) {
        u_puts("[WL64] term surface fail\n");
        u_exit(4);
    }
    wl64_surface_set_title((int)conn, TERM_SID, "TERM");
    wl64_surface_commit((int)conn, TERM_SID);
    u_puts("[WL64] term client up\n");

    /* exec argv: U_GUI_ARG_VA'da komut satiri (or. "wlterm64 -c \"echo hi\"") */
    {
        const char *args = (const char *)(unsigned long)U_GUI_ARG_VA;
        if (args && args[0]) {
            const char *p = args;
            while (*p == ' ' || *p == '\t') p++;
            if (*p && *p != '-') {
                while (*p && *p != ' ' && *p != '\t') p++;
                while (*p == ' ' || *p == '\t') p++;
            }
            if (p[0] == '-' && p[1] == 'c') {
                p += 2;
                while (*p == ' ' || *p == '\t') p++;
            }
            char icmd[240];
            int ii = 0;
            if (*p == '"') {
                p++;
                while (*p && *p != '"' && ii < 239) icmd[ii++] = *p++;
            } else {
                while (*p && ii < 239) icmd[ii++] = *p++;
            }
            icmd[ii] = 0;
            if (ii > 0) {
                term_exec((int)conn, icmd, &cur_w, &cur_h, &shm_id, &pix);
                term_prompt();
                term_full_flush((int)conn, pix, cur_w, cur_h);
            }
        }
    }

    for (;;) {
        int got = 0;
        for (int i = 0; i < 64; i++) {
            struct wl64_msg m;
            int r = wl64_recv_msg((int)conn, &m);
            if (r != 1) break;
            got = 1;
            if (m.opcode == WL_EV_CLOSE) {
                (void)u_shm_unmap((int)shm_id);
                (void)u_shm_destroy((int)shm_id);
                (void)wl64_close((int)conn);
                u_exit(0);
            } else if (m.opcode == WL_EV_KEY && m.b) {
                term_key((int)conn, pix, cur_w, cur_h, m.a, (int)m.c,
                         &cur_w, &cur_h, &shm_id, &pix);
            } else if (m.opcode == WL_EV_CONFIGURE) {
                term_apply_configure((int)conn, (int)m.a, (int)m.b,
                                     &cur_w, &cur_h, &shm_id, &pix);
            } else if (m.opcode == WL_EV_I3_EVENT) {
                term_handle_i3_event((int)conn, &m, &cur_w, &cur_h,
                                     &shm_id, &pix);
            }
        }
        if (term_job_pump()) {
            term_full_flush((int)conn, pix, cur_w, cur_h);
        }
        if (!got) u_sleep_ms(5);
    }
}

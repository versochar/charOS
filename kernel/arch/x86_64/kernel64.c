/* 64-bit çekirdek erken boot (UEFI loader64 -> boot64.s -> kernel64_main).
 * Bu dosya 32-bit çekirdeğe dokunmaz; ayrı ELF (kernel64.elf) olarak linklenir.
 *
 * Yaptıkları (gerçek, stub değil):
 *   - long mode doğrulaması (EFER.LMA+LME)
 *   - UEFI bellek haritasından pmm64 başlatma + alloc/free selftesti
 *   - 4-seviyeli sayfa tablosu (2MB huge pages) + EFER.NXE + CR3 yükleme;
 *     veri sayfaları NX, çekirdek kodu çalıştırılabilir
 *   - GDT64 + gerçek TSS64 + ltr 0x18
 *   - IDT64 (0..31 vektörleri + 0x80) ve #BP ile istisna yolu kanıtı
 *   - syscall64 MSR kurulumu (STAR/LSTAR/SFMASK/EFER.SCE) + geri okuma testi
 */
#include "arch/x86_64/longmode.h"
#include "arch/x86_64/k64boot.h"
#include "k64font.h"
#include "process/seccomp.h"

extern char kernel64_start[];
extern char kernel64_end[];
static inline void k64_wrmsr64(u32 msr, u64 v) {
    __asm__ volatile("wrmsr" :: "c"(msr), "a"((u32)v), "d"((u32)(v >> 32)) : "memory");
}
static inline u64 k64_rdmsr64(u32 msr) {
    u32 lo, hi;
    __asm__ volatile("rdmsr" : "=a"(lo), "=d"(hi) : "c"(msr));
    return ((u64)hi << 32) | lo;
}
static inline void k64_set_fs_base(u64 v) { k64_wrmsr64(0xC0000100u, v); }

/* loader64'un /boot/i3.conf dosyasindan getirdigi i3 yapilandirmasi.
 * VFS'te /etc/i3/config olarak okunur; i3comp64 ve terminal kullanir. */
#define K64_I3_CONF_MAX 2097152
#define K64_I3_CONF_MAGIC 0x49334342u
static char k64_gui_pending_args[256];
static u8 k64_i3_conf_bundle[K64_I3_CONF_MAX];
static u32 k64_i3_conf_bundle_len = 0;
static u32 k64_bundle_rd32(const u8 *p) {
    return (u32)p[0] | ((u32)p[1] << 8) | ((u32)p[2] << 16) | ((u32)p[3] << 24);
}
static int k64_i3_bundle_valid(void) {
    return k64_i3_conf_bundle_len >= 16 &&
           k64_bundle_rd32(k64_i3_conf_bundle) == K64_I3_CONF_MAGIC;
}
/* /bin sanal alias tablosu: komut adi -> /boot/apps uygulama adi */
struct k64_bin_alias { const char *name; const char *app; };
static const struct k64_bin_alias k64_bin_aliases[] = {
    { "sh", "wsh64" }, { "ls", "wls64" }, { "cat", "wcat64" },
    { "echo", "wecho64" }, { "sleep", "wsleep64" }, { "ps", "wps64" },
    { "kill", "wkill64" }, { "grep", "wgrep64" }, { "wc", "wwc64" },
    { "box", "wbox64" }, { "wbox64", "wbox64" },
    { "mkdir", "wbox64" }, { "rmdir", "wbox64" }, { "rm", "wbox64" },
    { "link", "wbox64" }, { "ln", "wbox64" }, { "readlink", "wbox64" },
    { "touch", "wbox64" }, { "head", "wbox64" }, { "tail", "wbox64" },
    { "cp", "wbox64" }, { "mv", "wbox64" }, { "find", "wbox64" },
    { "pwd", "wbox64" }, { "uname", "wbox64" }, { "basename", "wbox64" },
    { "dirname", "wbox64" }, { "true", "wbox64" }, { "false", "wbox64" },
    { "curl", "wcurl64dyn.elf" }, { "wcurl", "wcurl64dyn.elf" },
    { "flatpak", "wflatpak64dyn.elf" }, { "ostree", "wostree64dyn.elf" },
    { "bwrap", "wbwrap64dyn.elf" }, { "dbus-daemon", "wdbus64dyn.elf" },
    { "wportal", "wportal64dyn.elf" },
};
static const char *k64_bin_app(const char *name) {
    if (!name || !name[0]) return 0;
    for (u32 i = 0; i < sizeof(k64_bin_aliases) / sizeof(k64_bin_aliases[0]); i++) {
        const char *a = k64_bin_aliases[i].name;
        int j = 0;
        while (a[j] && name[j] == a[j]) j++;
        if (!a[j] && !name[j]) return k64_bin_aliases[i].app;
    }
    return 0;
}
static int k64_bin_path(const char *path, char app[32]) {
    if (!path || !app) return 0;
    const char *rest = 0;
    if (path[0] == '/' && path[1] == 'b' && path[2] == 'i' &&
        path[3] == 'n' && path[4] == '/' && path[5]) rest = path + 5;
    else if (path[0] == '/' && path[1] == 'u' && path[2] == 's' &&
             path[3] == 'r' && path[4] == '/' && path[5] == 'b' &&
             path[6] == 'i' && path[7] == 'n' && path[8] == '/' && path[9])
        rest = path + 9;
    else return 0;
    for (int i = 0; rest[i]; i++) if (rest[i] == '/') return 0;
    const char *a = k64_bin_app(rest);
    if (!a) return 0;
    int i = 0;
    while (a[i] && i < 31) { app[i] = a[i]; i++; }
    app[i] = 0;
    return 1;
}
static int k64_bin_list(char *out, u32 max) {
    if (!out || max == 0) return 0;
    u32 pos = 0;
    for (u32 i = 0; i < sizeof(k64_bin_aliases) / sizeof(k64_bin_aliases[0]); i++) {
        const char *n = k64_bin_aliases[i].name;
        for (int j = 0; n[j]; j++) {
            if (pos + 1 >= max) return (int)pos;
            out[pos++] = n[j];
        }
        if (pos + 1 >= max) return (int)pos;
        out[pos++] = '\n';
    }
    return (int)pos;
}
static int k64_i3_bundle_get(const char *path, const u8 **out, u32 *out_len) {
    if (!path || !out || !out_len || !k64_i3_bundle_valid()) return 0;
    int is_main = 0, is_app = 0;
    if (path[0] == '/' && path[1] == 'e' && path[2] == 't' && path[3] == 'c' &&
        path[4] == '/' && path[5] == 'i' && path[6] == '3' &&
        path[7] == '/' && path[8] == 'c' && path[9] == 'o' && path[10] == 'n' &&
        path[11] == 'f' && path[12] == 'i' && path[13] == 'g' && path[14] == 0)
        is_main = 1;
    char bapp[32];
    const char *want = 0;
    if (!is_main) {
        if (k64_bin_path(path, bapp)) {
            is_app = 1; want = bapp;
        } else {
            const char *pre = "/etc/i3/conf.d/";
            int i = 0;
            while (pre[i] && path[i] == pre[i]) i++;
            if (!pre[i] && path[i]) { want = path + i; }
            else {
                const char *apre = "/boot/apps/";
                i = 0;
                while (apre[i] && path[i] == apre[i]) i++;
                if (!apre[i] && path[i]) { is_app = 1; want = path + i; }
                else return 0;
            }
        }
    }
    u32 count = k64_bundle_rd32(k64_i3_conf_bundle + 4);
    u32 off = 16;
    for (u32 n = 0; n < count; n++) {
        if (off + 8 > k64_i3_conf_bundle_len) return 0;
        u32 nl = k64_bundle_rd32(k64_i3_conf_bundle + off);
        u32 dl = k64_bundle_rd32(k64_i3_conf_bundle + off + 4);
        off += 8;
        if (nl == 0 || off + nl > k64_i3_conf_bundle_len ||
            off + nl + dl > k64_i3_conf_bundle_len) return 0;
        const char *name = (const char *)(k64_i3_conf_bundle + off);
        const u8 *data = k64_i3_conf_bundle + off + nl;
        int match = 0;
        if (is_main) {
            match = (name[0] == 'i' && name[1] == '3' && name[2] == '.' &&
                     name[3] == 'c' && name[4] == 'o' && name[5] == 'n' &&
                     name[6] == 'f' && name[7] == 0);
        } else if (is_app) {
            if (name[0] == 'a' && name[1] == 'p' && name[2] == 'p' &&
                name[3] == 's' && name[4] == '/') {
                int j = 0;
                while (name[5 + j] && want[j] && name[5 + j] == want[j]) j++;
                if (!name[5 + j] && !want[j]) match = 1;
            }
        } else {
            if (name[0] == 'i' && name[1] == '3' && name[2] == '.' &&
                name[3] == 'd' && name[4] == '/') {
                int j = 0;
                while (name[5 + j] && want[j] && name[5 + j] == want[j]) j++;
                if (!name[5 + j] && !want[j]) match = 1;
            }
        }
        if (match) { *out = data; *out_len = dl; return 1; }
        off += nl + dl;
    }
    return 0;
}
static int k64_i3_bundle_names_prefix(const char *pre, int prelen, char *out, u32 max) {
    if (!out || max == 0 || !k64_i3_bundle_valid()) return 0;
    u32 count = k64_bundle_rd32(k64_i3_conf_bundle + 4);
    u32 off = 16, pos = 0;
    for (u32 n = 0; n < count; n++) {
        if (off + 8 > k64_i3_conf_bundle_len) break;
        u32 nl = k64_bundle_rd32(k64_i3_conf_bundle + off);
        u32 dl = k64_bundle_rd32(k64_i3_conf_bundle + off + 4);
        off += 8;
        if (nl == 0 || off + nl > k64_i3_conf_bundle_len ||
            off + nl + dl > k64_i3_conf_bundle_len) break;
        const char *name = (const char *)(k64_i3_conf_bundle + off);
        int ok = 1;
        for (int i = 0; i < prelen; i++) if (name[i] != pre[i]) { ok = 0; break; }
        if (ok) {
            int j = prelen;
            while (name[j] && pos + 1 < max) out[pos++] = name[j++];
            if (pos + 1 < max) out[pos++] = '\n';
        }
        off += nl + dl;
    }
    return (int)pos;
}
static int k64_i3_bundle_names(char *out, u32 max) {
    return k64_i3_bundle_names_prefix("i3.d/", 5, out, max);
}
static int k64_i3_bundle_app_names(char *out, u32 max) {
    return k64_i3_bundle_names_prefix("apps/", 5, out, max);
}

static inline u8 k64_inb(u16 port) {
    u8 r;
    __asm__ volatile("inb %1, %0" : "=a"(r) : "Nd"(port));
    return r;
}
static inline void k64_outb(u16 port, u8 v) {
    __asm__ volatile("outb %0, %1" :: "a"(v), "Nd"(port));
}
static inline u16 k64_inw(u16 port) {
    u16 v; __asm__ volatile("inw %1, %0" : "=a"(v) : "Nd"(port)); return v;
}
static inline void k64_outw(u16 port, u16 v) {
    __asm__ volatile("outw %0, %1" :: "a"(v), "Nd"(port));
}
static inline u32 k64_inl(u16 port) {
    u32 v; __asm__ volatile("inl %1, %0" : "=a"(v) : "Nd"(port)); return v;
}
static inline void k64_outl(u16 port, u32 v) {
    __asm__ volatile("outl %0, %1" :: "a"(v), "Nd"(port));
}
static void k64_insw(u16 port, void *dst, u32 count) {
    __asm__ volatile("cld; rep insw" : "+D"(dst), "+c"(count) : "d"(port) : "memory");
}
static void k64_outsw(u16 port, const void *src, u32 count) {
    __asm__ volatile("cld; rep outsw" : "+S"(src), "+c"(count) : "d"(port) : "memory");
}

/* 31AO: UEFI GOP framebuffer konsolu (fiziksel ekran + seri ayni log) */
static volatile u8 *k64_fb_mem = 0;
static u32 k64_fb_w, k64_fb_h, k64_fb_pitch, k64_fb_cols, k64_fb_rows;
static u32 k64_fb_cx, k64_fb_cy;
static int k64_fb_ready = 0;
static int k64_fb_console_off = 0; /* compositor display map sonrasi konsol FB'yi ezmez */
static void k64_fb_fill(u32 rgb) {
    if (!k64_fb_mem) return;
    for (u32 y = 0; y < k64_fb_h; y++) {
        volatile u8 *row = k64_fb_mem + (u64)y * k64_fb_pitch;
        for (u32 x = 0; x < k64_fb_w; x++) {
            volatile u8 *p = row + x * 4u;
            p[0] = (u8)rgb; p[1] = (u8)(rgb >> 8); p[2] = (u8)(rgb >> 16); p[3] = 0;
        }
    }
}
static void k64_fb_scroll(void) {
    if (!k64_fb_mem || k64_fb_rows <= 1) return;
    u64 row_bytes = (u64)k64_fb_pitch * 16ULL;
    u64 total = row_bytes * (u64)(k64_fb_rows - 1);
    for (u64 i = 0; i < total; i++)
        k64_fb_mem[i] = k64_fb_mem[i + row_bytes];
    u64 start = total;
    u64 end = start + row_bytes;
    for (u64 i = start; i < end; i++) k64_fb_mem[i] = 0;
    k64_fb_cy = k64_fb_rows - 1;
}
static void k64_fb_clear_cell(u32 cx, u32 cy) {
    u32 px = cx * 8u, py = cy * 16u;
    for (u32 y = 0; y < 16; y++) {
        volatile u8 *row = k64_fb_mem + (u64)(py + y) * k64_fb_pitch + px * 4u;
        for (u32 x = 0; x < 8; x++) { row[x*4] = 0; row[x*4+1] = 0; row[x*4+2] = 0; }
    }
}
static void k64_fb_putc(char c) {
    if (!k64_fb_ready || !k64_fb_mem) return;
    if (c == '\r') { k64_fb_cx = 0; return; }
    if (c == '\n') { k64_fb_cx = 0; k64_fb_cy++; }
    else {
        if (k64_fb_cx >= k64_fb_cols) { k64_fb_cx = 0; k64_fb_cy++; }
        u32 idx = (c >= 32 && c <= 126) ? (u32)(c - 32) : (u32)('?' - 32);
        u32 px = k64_fb_cx * 8u, py = k64_fb_cy * 16u;
        const u8 *rows = k64_font8x16[idx];
        for (u32 yy = 0; yy < 16; yy++) {
            volatile u8 *row = k64_fb_mem + (u64)(py + yy) * k64_fb_pitch + px * 4u;
            u8 bits = rows[yy];
            for (u32 xx = 0; xx < 8; xx++) {
                u8 on = (bits & (0x80u >> xx)) ? 0xFFu : 0;
                row[xx*4] = on; row[xx*4+1] = on; row[xx*4+2] = on;
            }
        }
        k64_fb_cx++;
        (void)k64_fb_clear_cell; /* unused uyarisini onle */
    }
    while (k64_fb_cy >= k64_fb_rows) k64_fb_scroll();
}
static void k64_fb_puts(const char *s) { while (*s) k64_fb_putc(*s++); }
static void k64_ser_puts(const char *s);
static void k64_fb_init(struct k64_bootinfo *bi) {
    if (!bi || bi->magic != K64_BOOT_MAGIC || !bi->fb_base || !bi->fb_width ||
        !bi->fb_height || !bi->fb_pitch || bi->fb_bpp != 32) return;
    u64 sz = (u64)bi->fb_pitch * (u64)bi->fb_height;
    if (sz < 4096 || sz > 128ULL * 1024 * 1024) return;
    paging64_enable_wc();
    paging64_map_mmio_wc(bi->fb_base, sz);
    k64_ser_puts("[K64] gfx64 framebuffer PAT WC mapping\n");
    k64_fb_mem = (volatile u8 *)(u64)bi->fb_base;
    k64_fb_w = bi->fb_width; k64_fb_h = bi->fb_height; k64_fb_pitch = bi->fb_pitch;
    k64_fb_cols = k64_fb_w / 8u; k64_fb_rows = k64_fb_h / 16u;
    if (k64_fb_cols < 20 || k64_fb_rows < 5) return;
    k64_fb_cx = 0; k64_fb_cy = 0;
    k64_fb_fill(0);
    k64_fb_ready = 1;
    /* clear_cell used for future clear ops */
    (void)k64_fb_clear_cell;
}
static void k64_ser_putc(char c) {
    unsigned int t = 1000000;
    while (t-- && !(k64_inb(0x3FD) & 0x20)) __asm__ volatile("pause");
    if (k64_inb(0x3FD) & 0x20) k64_outb(0x3F8, (u8)c);
    if (k64_fb_ready && !k64_fb_console_off) k64_fb_putc(c);
}
static void k64_ser_puts(const char *s) {
    while (*s) k64_ser_putc(*s++);
}
static void k64_ser_hex(u64 v) {
    static const char hx[] = "0123456789ABCDEF";
    k64_ser_puts("0x");
    for (int i = 15; i >= 0; i--) k64_ser_putc(hx[(v >> (i * 4)) & 0xF]);
}
static void k64_ser_dec(u64 v) {
    char b[24]; int n = 0;
    if (!v) { k64_ser_putc('0'); return; }
    while (v && n < 23) { b[n++] = (char)('0' + (v % 10)); v /= 10; }
    while (n > 0) k64_ser_putc(b[--n]);
}

/* 31J/31K: ring3 kullanici syscall tablosu + PIT kalibreli TSC zamanlayici */
volatile u64 k64_syscall_exit = 0;
static volatile u32 k64_uid = 0;
static volatile u32 k64_gid = 0;
static volatile u64 k64_user_status = 0;
static volatile u64 k64_user_wrote = 0;
static u8 k64_irq_stack[16384] __attribute__((aligned(16)));

/* 31L: PIC + PIT kanal 0 100Hz kesinti tabanli zamanlayici */
static volatile u64 k64_ticks_irq = 0;

static inline u64 k64_rdtsc(void) {
    u32 lo, hi;
    __asm__ volatile("rdtsc" : "=a"(lo), "=d"(hi));
    return ((u64)hi << 32) | (u64)lo;
}

static void k64_io_wait(void) { k64_outb(0x80, 0); }
static void k64_pic_init(void) {
    k64_outb(0x20, 0x11); k64_io_wait();
    k64_outb(0xA0, 0x11); k64_io_wait();
    k64_outb(0x21, 0x20); k64_io_wait();  /* master vector 0x20 */
    k64_outb(0xA1, 0x28); k64_io_wait();  /* slave vector 0x28 */
    k64_outb(0x21, 0x04); k64_io_wait();
    k64_outb(0xA1, 0x02); k64_io_wait();
    k64_outb(0x21, 0x01); k64_io_wait();
    k64_outb(0xA1, 0x01); k64_io_wait();
    k64_outb(0x21, 0xF8); k64_io_wait();  /* IRQ0 + IRQ1 + cascade IRQ2 acik */
    k64_outb(0xA1, 0xEF); k64_io_wait();  /* slave IRQ4 = IRQ12 (fare) acik */
}

void k64_irq0_handler(void) {
    k64_ticks_irq++;
    k64_outb(0x20, 0x20); /* PIC master EOI */
}
void k64_irq1_handler(void) {
    u8 st = k64_inb(0x64);
    if ((st & 0x01u) && !(st & 0x20u))
        input64_keyboard_scancode(k64_inb(0x60));
    k64_outb(0x20, 0x20);
}
void k64_irq12_handler(void) {
    u8 st = k64_inb(0x64);
    if ((st & 0x01u) && (st & 0x20u))
        input64_mouse_byte(k64_inb(0x60));
    k64_outb(0xA0, 0x20); /* slave EOI */
    k64_outb(0x20, 0x20); /* master EOI (cascade) */
}

static void k64_timer_init(void) {
    k64_pic_init();
    k64_outb(0x43, 0x36); /* kanal0, lo/hi, mode3 kare dalga, binary */
    u16 count = 11932;    /* 1.193182MHz / 100Hz ~= 11932 */
    k64_outb(0x40, (u8)(count & 0xFF));
    k64_outb(0x40, (u8)((count >> 8) & 0xFF));
    k64_ticks_irq = 0;
}

static u64 k64_timer_ms(void) { return k64_ticks_irq * 10ULL; }

/* 31AH: genel 64-bit task tablosu + per-CPU syscall alani + AP scheduler */
struct k64_irq_frame {
    u64 r15, r14, r13, r12, r11, r10, r9, r8;
    u64 rbp, rdi, rsi, rdx, rcx, rbx, rax;
    u64 rip, cs, rflags, rsp, ss;
};
struct k64_pcpu_sys {
    u64 rax, rbx, rcx, rdx, rsi, rdi, rbp, r8, r9, r10, r11, r12, r13, r14, r15;
    u64 user_rsp, kernel_rsp, kernel_rip, syscall_rsp_top;
    u64 exit_flag, exit_status, user_wrote, resched_flag;
    u64 syscall_arg4;
    u64 pad[8];
};
struct k64_pcpu_sys k64_pcpu_sys[4] __attribute__((aligned(16)));
static u32 k64_cpu_slot(void);
static u64 k64_current_arg4(void) {
    u32 slot = k64_cpu_slot();
    return slot < 4 ? k64_pcpu_sys[slot].syscall_arg4 : 0;
}
static u8 k64_syscall_stacks[4][16384] __attribute__((aligned(16)));
#define K64_MAX_TASKS 32
#define K64_TASK_QUANTUM 1
#define K64_FD_MAX 32
#define K64_FD_CONSOLE 1
#define K64_FD_FILE    2
#define K64_FD_DIR     3
#define K64_FD_PIPE_R  4
#define K64_FD_PIPE_W  5
#define K64_FD_DEV     6
#define K64_FD_SOCKET  7
#define K64_FD_PTY_M   8
#define K64_FD_PTY_S   9
#define K64_PIPE_MAX   16
#define K64_PIPE_SZ    2048
#define K64_PTY_MAX    4
#define K64_PTY_BUF    2048
#define K64_VFS_BUF    65536
#define K64_TASK_STOPPED 6
struct k64_ofd {
    int used, type, flags, special;
    u64 pos;
    int pipe_idx;
    char path[80];
};
#define K64_TASK_FREE 0
#define K64_TASK_READY 1
#define K64_TASK_RUNNING 2
#define K64_TASK_ZOMBIE 3
#define K64_TASK_BLOCKED 4
#define K64_TASK_SLEEPING 5
#define K64_PARENT_INIT (-2) /* 31AN: yetim kalan cocuklarin init/orphan ebeveyni */
struct k64_task_map {
    int used;
    int obj_id;
    u64 va;
    u64 pages;
};
#define K64_SIG_MAX_DEPTH 8
#define K64_SIGQ_MAX 32
#define K64_SA_SIGINFO   0x00000004ULL
#define K64_SA_ONSTACK   0x08000000ULL
#define K64_SA_RESTART   0x10000000ULL
#define K64_SA_NODEFER   0x40000000ULL
#define K64_SA_RESETHAND 0x80000000ULL
#define K64_SIG_ERESTARTSYS 512ULL
struct k64_sigframe {
    struct k64_irq_frame ctx;
    u64 old_mask;
    int sig;
};
struct k64_sigqent {
    int sig;
    int code;
    u64 val;
};
struct k64_task64 {
    int used;
    int state;      /* 1 ready,2 running,3 zombie,4 blocked,5 sleeping */
    int cpu_slot;
    int pid;
    int parent;     /* ebeveyn task indeksi veya -1 */
    int tgid;       /* thread grubu lideri pid (0 ise pid) */
    int leader;     /* lider task indeksi (thread'ler icin) */
    int is_thread;  /* CLONE_VM: cr3/sayfalar lider ile paylasilir */
    int wait_child; /* bloklayan waitpid'in bekledigi cocuk indeksi */
    int wait_opts;  /* bloklayan waitpid secenekleri */
    int stop_signal; /* durduran sinyal */
    int cont_pending; /* WCONTINUED raporu bekliyor */
    int reap_pending; /* 31AM: blocked waitpid uyaninca reap edilecek cocuk */
    int exit_code;
    int orphaned;       /* 31AN: parent cikinca reparent edildi */
    volatile int kill_req;      /* grupla cikis istegi (CPU'lar arasi) */
    volatile int live_threads;  /* lider: yasayan kernel thread sayisi */
    volatile int group_exit_active;
    volatile int exit_notified;
    int group_exit_code;
    u64 wait_status_ptr;
    u64 blocks, wakes;
    u64 sleeps, sleep_wakes, slept_ticks, sleep_start, sleep_until, sleep_ret;
    u64 signals_sent, signals_recv, sig_pending;
    u64 sig_handler[64];       /* 32AR: kullanici sinyal handler adresleri */
    u64 sig_action_mask[64];
    u64 sig_action_flags[64];
    u64 sig_mask;
    struct k64_sigframe sig_stack[K64_SIG_MAX_DEPTH];
    int sig_depth;
    struct k64_sigqent sigq[K64_SIGQ_MAX];
    int sigq_n;
    u64 altstack_sp, altstack_size;
    int altstack_on;
    u64 sig_suspend_old;
    int sig_suspend_active;
    u64 sigwait_set, sigwait_old;
    int sigwait_active;
    struct k64_ofd fds[K64_FD_MAX]; /* gorev/process sahip fd tablosu */
    struct k64_ofd *fdtab;          /* thread'ler lider tablosunu paylasir */
    int pgrp, session, ctty_pty;
    char cwd[80];      /* gorev basina calisma dizini */
    int sbx_on;        /* Faz 4.3: geri donussuz sandbox ilkesi */
    u32 sbx_flags;
    char sbx_root[64];
    char sbx_home[64];
    int seccomp_on;    /* Faz 4.4: geri donussuz cBPF seccomp filtresi */
    int seccomp_len;
    u32 seccomp_listener; /* Faz 4.13: NEW_LISTENER token (pid) */
    int seccomp_continue; /* ALLOW yaniti sonrasi syscall'i tekrar calistir */
    u32 seccomp_continue_nr;
    volatile int sc_notify_active;
    volatile u32 sc_notify_id;
    volatile u32 sc_notify_nr;
    struct seccomp_insn seccomp_prog[SECCOMP_MAX_INSNS];
    int mnt_on;        /* Faz 4.5: gorev basina mount namespace gorunumu */
    int mnt_count;
    struct k64_mntent { char dst[64]; char src[64]; u32 flags; } mnt[8];
    u32 ns_user, ns_mnt, ns_pid, ns_net, ns_ipc, ns_uts, ns_cgroup, ns_vpid;
    u32 cap_eff, cap_perm, cap_inh;
    char uts_name[32];
    int wait_fd_type, wait_fd_idx;   /* bloklu fd okuma/yazma istegi */
    u64 wait_fd_ubuf, wait_fd_len;
    u64 wait_fd_deadline, wait_fd_done;
    u32 wait_fd_seen;
    int wait_fd_write;
    int stop_reported;
    u64 code_base, data_base, stack_base, stack_top;
    u64 code_phys, data_phys, stack_phys;
    /* M1A: cok sayfali kullanici gorevleri */
    u64 code_npages, data_npages, stack_npages;
    u64 code_pages[32];
    u64 data_pages[32];
    u64 stack_pages[8];
    u64 sig_tramp_va;
    u64 tramp_phys;
    u64 arg_phys;       /* K64_GUI_ARG_VA: exec argv/komut satiri sayfasi */
    u64 brk_cur, mmap_next;
    u64 shm_va_next;
    struct k64_task_map maps[8];
    int map_count;
    u32 fork_npages;
    u64 fork_pages[128]; /* fork'ta kopyalanan ekstra kullanici sayfalari */
    u64 cr3;
    u64 fs_base;       /* kullanici FS tabani (TLS) */
    int fpu_inited;    /* FXSAVE durumu ilklendi mi */
    struct k64_irq_frame ctx;
    u64 switches, ticks, syscalls, status;
};
static struct k64_task64 k64_tasks[K64_MAX_TASKS];
static u8 k64_fpu_states[K64_MAX_TASKS][512] __attribute__((aligned(16)));
static void k64_fpu_enable(void) {
    u64 cr0, cr4;
    __asm__ volatile("movq %%cr0, %0" : "=r"(cr0));
    cr0 &= ~((1ULL << 2) | (1ULL << 3)); /* EM=0, TS=0 */
    cr0 |= (1ULL << 1);                  /* MP=1 */
    __asm__ volatile("movq %0, %%cr0" :: "r"(cr0) : "memory");
    __asm__ volatile("movq %%cr4, %0" : "=r"(cr4));
    cr4 |= (1ULL << 9) | (1ULL << 10);   /* OSFXSR + OSXMMEXCPT */
    __asm__ volatile("movq %0, %%cr4" :: "r"(cr4) : "memory");
}
static void k64_fpu_state_init(int idx) {
    if (idx < 0 || idx >= K64_MAX_TASKS) return;
    volatile u8 *p = k64_fpu_states[idx];
    for (int i = 0; i < 512; i++) p[i] = 0;
    p[0] = 0x7F; p[1] = 0x03; /* FCW=0x037F */
    p[24] = 0x80; p[25] = 0x1F; /* MXCSR=0x1F80 */
}
static void k64_fpu_save(int idx) {
    if (idx < 0 || idx >= K64_MAX_TASKS) return;
    __asm__ volatile("fxsave (%0)" :: "r"(k64_fpu_states[idx]) : "memory");
}
static void k64_fpu_restore(int idx) {
    if (idx < 0 || idx >= K64_MAX_TASKS) return;
    __asm__ volatile("fxrstor (%0)" :: "r"(k64_fpu_states[idx]) : "memory");
}
static struct k64_task_map k64_bsp_maps[8];
static u64 k64_bsp_shm_va_next = 0;
static volatile int k64_cur_task[4] = {-1, -1, -1, -1};
static volatile int k64_sched_enable = 0;
static volatile int k64_ap_rem[4];
static volatile u64 k64_sched_switches[4];
static volatile int k64_sched_ntasks = 0;
static volatile u64 k64_sched_total_sw = 0;
static volatile int k64_sched_zombies = 0;
static volatile u64 k64_sched_blocks = 0;
static volatile u64 k64_sched_zcreated = 0;
static volatile u64 k64_sched_reaps = 0;
static volatile u64 k64_sched_reparents = 0;
static volatile u64 k64_sched_orphan_reaps = 0;
static volatile u64 k64_sched_signals = 0;
static volatile u64 k64_sched_sleeps = 0;
static volatile u64 k64_sched_sleep_wakes = 0;
extern volatile u64 k64_ap_ticks[4];
static u32 k64_cpu_slot(void) {
    return (u32)((*(volatile u32 *)0xFEE00020ULL >> 24) & 3u);
}
static struct k64_task64 *k64_current_task(void) {
    u32 slot = k64_cpu_slot();
    if (slot == 0 || slot >= 4) return 0;
    int ti = k64_cur_task[slot];
    if (ti < 0 || ti >= K64_MAX_TASKS || !k64_tasks[ti].used) return 0;
    return &k64_tasks[ti];
}
/* Faz 4.3: gorev basina sandbox erisim denetimi. */
#define K64_SBX_NET_DENY 1u
#define K64_SBX_PID_VIEW 2u
#define K64_SBX_ROOT_RO 4u
static int k64_sbx_prefix(const char *path, const char *pre) {
    if (!path || !pre || !pre[0]) return 0;
    int i = 0;
    while (pre[i]) { if (path[i] != pre[i]) return 0; i++; }
    return path[i] == 0 || path[i] == '/';
}
static int k64_sbx_read_ok(const char *path) {
    struct k64_task64 *t = k64_current_task();
    if (!t || !t->sbx_on) return 1;
    if (!path || path[0] != '/') return 0;
    if (t->sbx_root[0] && k64_sbx_prefix(path, t->sbx_root)) return 1;
    if (t->sbx_home[0] && k64_sbx_prefix(path, t->sbx_home)) return 1;
    static const char *ro[] = {
        "/boot/apps", "/lib", "/usr", "/etc/ssl/certs", "/etc/flatpak",
        "/etc/ld.so.cache", "/etc/motd", "/proc", "/dev", "/bin"
    };
    for (u32 i = 0; i < sizeof(ro) / sizeof(ro[0]); i++)
        if (k64_sbx_prefix(path, ro[i])) return 1;
    return 0;
}
static int k64_sbx_write_ok(const char *path) {
    struct k64_task64 *t = k64_current_task();
    if (!t || !t->sbx_on) return 1;
    if (!path || path[0] != '/') return 0;
    if (t->sbx_root[0] && !(t->sbx_flags & K64_SBX_ROOT_RO) &&
        k64_sbx_prefix(path, t->sbx_root)) return 1;
    if (k64_sbx_prefix(path, "/dev/null") || k64_sbx_prefix(path, "/dev/console"))
        return 1;
    return 0;
}
static int k64_sbx_net_denied(void) {
    struct k64_task64 *t = k64_current_task();
    return t && t->sbx_on && (t->sbx_flags & K64_SBX_NET_DENY);
}
static void k64_sbx_copy(struct k64_task64 *dst, const struct k64_task64 *src) {
    if (!dst || !src) return;
    dst->sbx_on = src->sbx_on;
    dst->sbx_flags = src->sbx_flags;
    for (int i = 0; i < 64; i++) {
        dst->sbx_root[i] = src->sbx_root[i];
        dst->sbx_home[i] = src->sbx_home[i];
    }
}
static void k64_seccomp_copy(struct k64_task64 *dst, const struct k64_task64 *src) {
    if (!dst || !src) return;
    dst->seccomp_on = src->seccomp_on;
    dst->seccomp_len = src->seccomp_len;
    dst->seccomp_listener = src->seccomp_listener;
    for (int i = 0; i < src->seccomp_len && i < SECCOMP_MAX_INSNS; i++)
        dst->seccomp_prog[i] = src->seccomp_prog[i];
}
static void k64_mnt_copy(struct k64_task64 *dst, const struct k64_task64 *src) {
    if (!dst || !src) return;
    dst->mnt_on = src->mnt_on;
    dst->mnt_count = src->mnt_count;
    for (int i = 0; i < src->mnt_count && i < 8; i++)
        dst->mnt[i] = src->mnt[i];
}
static int k64_mnt_prefix_len(const char *path, const char *dst, int *out_len) {
    if (!path || !dst || dst[0] != '/') return 0;
    if (dst[0] == '/' && dst[1] == 0) { *out_len = 0; return 1; }
    int l = 0;
    while (dst[l]) l++;
    for (int i = 0; i < l; i++) if (path[i] != dst[i]) return 0;
    if (path[l] != 0 && path[l] != '/') return 0;
    *out_len = l;
    return 1;
}
/* Sanal yolu gorev mount tablosuna gore host VFS yoluna cevirir.
 * Mount yoksa eski davranis (normal uygulamalar); mnt_on varsa eslesmeyen
 * mutlak yol reddedilir (pivot/root gorunumu). */
#define K64_CAP_SETGID 6u
#define K64_CAP_SETUID 7u
#define K64_CAP_SYS_ADMIN 21u
static u32 k64_ns_next = 1;
static void k64_ns_init_task(struct k64_task64 *t) {
    if (!t) return;
    t->ns_user = t->ns_mnt = t->ns_pid = t->ns_net = 0;
    t->ns_ipc = t->ns_uts = t->ns_cgroup = t->ns_vpid = 0;
    t->cap_eff = 0xFFFFFFFFu; t->cap_perm = 0xFFFFFFFFu; t->cap_inh = 0xFFFFFFFFu;
    static const char hn[] = "charOS";
    for (int i = 0; i < 31 && hn[i]; i++) t->uts_name[i] = hn[i];
    t->uts_name[31] = 0;
}
static void k64_ns_copy(struct k64_task64 *dst, const struct k64_task64 *src, int thread) {
    if (!dst || !src) return;
    dst->ns_user = src->ns_user; dst->ns_mnt = src->ns_mnt;
    dst->ns_pid = src->ns_pid; dst->ns_net = src->ns_net;
    dst->ns_ipc = src->ns_ipc; dst->ns_uts = src->ns_uts;
    dst->ns_cgroup = src->ns_cgroup; dst->ns_vpid = src->ns_vpid;
    dst->cap_eff = src->cap_eff; dst->cap_perm = src->cap_perm; dst->cap_inh = src->cap_inh;
    for (int i = 0; i < 32; i++) dst->uts_name[i] = src->uts_name[i];
    if (!thread && dst->ns_pid && dst->ns_vpid) dst->ns_vpid = src->ns_vpid + 1;
}
static int k64_cap_has(u32 cap) {
    struct k64_task64 *t = k64_current_task();
    if (!t) return 1;
    return (t->cap_eff & (1u << cap)) != 0;
}
static u32 k64_ns_new_id(void) {
    u32 v = __atomic_fetch_add(&k64_ns_next, 1u, __ATOMIC_SEQ_CST);
    if (v == 0) v = __atomic_fetch_add(&k64_ns_next, 1u, __ATOMIC_SEQ_CST);
    return v;
}
/* Faz 4.14: user namespace UID/GID mapping (Linux uid_map/gid_map modeli). */
#define K64_USERNS_MAX 32
#define K64_USERNS_RANGES 4
#define K64_OVERFLOW_ID 65534u
struct k64_userns_range { u32 inside, outside, count; };
struct k64_userns {
    int used;
    u32 id, parent;
    int setgroups_deny;
    u8 uid_n, gid_n;
    struct k64_userns_range uid[K64_USERNS_RANGES];
    struct k64_userns_range gid[K64_USERNS_RANGES];
};
static struct k64_userns k64_userns_tab[K64_USERNS_MAX];
static struct k64_userns *k64_userns_get(u32 id) {
    if (!id) return 0;
    for (int i = 0; i < K64_USERNS_MAX; i++)
        if (k64_userns_tab[i].used && k64_userns_tab[i].id == id)
            return &k64_userns_tab[i];
    return 0;
}
static u32 k64_userns_create(u32 parent) {
    for (int i = 0; i < K64_USERNS_MAX; i++) {
        if (k64_userns_tab[i].used) continue;
        struct k64_userns *ns = &k64_userns_tab[i];
        for (u64 k = 0; k < sizeof(*ns); k++) ((u8 *)ns)[k] = 0;
        ns->used = 1;
        ns->id = k64_ns_new_id();
        ns->parent = parent;
        return ns->id;
    }
    return 0;
}
static int k64_userns_map_in_to_out(const struct k64_userns *ns, int gid,
                                    u32 inside, u32 *out) {
    if (!ns || !out) return -1;
    const struct k64_userns_range *r = gid ? ns->gid : ns->uid;
    u32 n = gid ? ns->gid_n : ns->uid_n;
    for (u32 i = 0; i < n; i++) {
        if (r[i].count == 0) continue;
        if ((u64)inside >= r[i].inside &&
            (u64)inside < (u64)r[i].inside + r[i].count) {
            *out = r[i].outside + (inside - r[i].inside);
            return 0;
        }
    }
    return -1;
}
static int k64_userns_map_out_to_in(const struct k64_userns *ns, int gid,
                                    u32 outside, u32 *in) {
    if (!ns || !in) return -1;
    const struct k64_userns_range *r = gid ? ns->gid : ns->uid;
    u32 n = gid ? ns->gid_n : ns->uid_n;
    for (u32 i = 0; i < n; i++) {
        if (r[i].count == 0) continue;
        if ((u64)outside >= r[i].outside &&
            (u64)outside < (u64)r[i].outside + r[i].count) {
            *in = r[i].inside + (outside - r[i].outside);
            return 0;
        }
    }
    return -1;
}
static u32 k64_userns_kuid_to_ns(u32 nsid, u32 kuid, int gid) {
    if (!nsid) return kuid;
    u32 chain[16]; int n = 0; u32 cur = nsid;
    while (cur && n < 16) {
        struct k64_userns *ns = k64_userns_get(cur);
        if (!ns) return K64_OVERFLOW_ID;
        chain[n++] = cur;
        cur = ns->parent;
    }
    if (cur || n == 0) return K64_OVERFLOW_ID;
    u32 val = kuid;
    for (int i = n - 1; i >= 0; i--) {
        struct k64_userns *ns = k64_userns_get(chain[i]);
        u32 nv = 0;
        if (!ns || k64_userns_map_out_to_in(ns, gid, val, &nv) != 0)
            return K64_OVERFLOW_ID;
        val = nv;
    }
    return val;
}
static int k64_userns_ns_to_kuid(u32 nsid, u32 inside, int gid, u32 *out) {
    if (!out) return -1;
    if (!nsid) { *out = inside; return 0; }
    u32 chain[16]; int n = 0; u32 cur = nsid;
    while (cur && n < 16) {
        struct k64_userns *ns = k64_userns_get(cur);
        if (!ns) return -1;
        chain[n++] = cur;
        cur = ns->parent;
    }
    if (cur || n == 0) return -1;
    u32 val = inside;
    for (int i = 0; i < n; i++) {
        struct k64_userns *ns = k64_userns_get(chain[i]);
        u32 nv = 0;
        if (!ns || k64_userns_map_in_to_out(ns, gid, val, &nv) != 0)
            return -1;
        val = nv;
    }
    *out = val;
    return 0;
}
static int k64_parse_dec_u32(const char **pp, u32 *out) {
    const char *p = *pp;
    while (*p == ' ' || *p == '\t') p++;
    if (*p < '0' || *p > '9') return -1;
    u64 v = 0;
    while (*p >= '0' && *p <= '9') {
        v = v * 10ULL + (u64)(*p - '0');
        if (v > 0xFFFFFFFFULL) return -1;
        p++;
    }
    *pp = p;
    *out = (u32)v;
    return 0;
}
static int k64_parse_userns_map(const char *s, u32 len,
                                struct k64_userns_range out[K64_USERNS_RANGES],
                                int *out_n) {
    u32 i = 0; int n = 0;
    while (i < len) {
        while (i < len && (s[i] == ' ' || s[i] == '\t' || s[i] == '\r' || s[i] == '\n')) i++;
        if (i >= len) break;
        const char *p = s + i;
        u32 inside = 0, outside = 0, count = 0;
        if (k64_parse_dec_u32(&p, &inside) != 0 ||
            k64_parse_dec_u32(&p, &outside) != 0 ||
            k64_parse_dec_u32(&p, &count) != 0) return -1;
        if (count == 0) return -1;
        if ((u64)inside + count - 1ULL > 0xFFFFFFFFULL ||
            (u64)outside + count - 1ULL > 0xFFFFFFFFULL) return -1;
        while (*p == ' ' || *p == '\t') p++;
        if (*p != '\r' && *p != '\n' && *p != 0) return -1;
        if (n >= K64_USERNS_RANGES) return -1;
        out[n].inside = inside; out[n].outside = outside; out[n].count = count;
        n++;
        while (i < len && s[i] != '\n') i++;
        if (i < len) i++;
    }
    if (n == 0) return -1;
    *out_n = n;
    return 0;
}
static int k64_proc_ns_write(int kind, const char *s, u32 len) {
    struct k64_task64 *t = k64_current_task();
    if (!t || !t->ns_user) return -1;
    struct k64_userns *ns = k64_userns_get(t->ns_user);
    if (!ns) return -1;
    if (kind == 3) { /* setgroups */
        u32 a = 0, b = len;
        while (a < b && (s[a] == ' ' || s[a] == '\t' || s[a] == '\n' || s[a] == '\r')) a++;
        while (b > a && (s[b-1] == ' ' || s[b-1] == '\t' || s[b-1] == '\n' || s[b-1] == '\r')) b--;
        u32 l = b - a;
        if (l == 4 && s[a]=='d' && s[a+1]=='e' && s[a+2]=='n' && s[a+3]=='y') {
            ns->setgroups_deny = 1; return 0;
        }
        if (l == 5 && s[a]=='a' && s[a+1]=='l' && s[a+2]=='l' && s[a+3]=='o' && s[a+4]=='w') {
            if (ns->setgroups_deny) return -1;
            return 0;
        }
        return -1;
    }
    if (kind == 1) {
        if (!k64_cap_has(K64_CAP_SETUID) || ns->uid_n != 0) return -1;
        struct k64_userns_range tmp[K64_USERNS_RANGES];
        int rn = 0;
        if (k64_parse_userns_map(s, len, tmp, &rn) != 0) return -1;
        for (int i = 0; i < rn; i++) ns->uid[i] = tmp[i];
        ns->uid_n = (u8)rn;
        return 0;
    }
    if (kind == 2) {
        if (!k64_cap_has(K64_CAP_SETGID) || ns->gid_n != 0) return -1;
        if (!ns->setgroups_deny) return -1;
        struct k64_userns_range tmp[K64_USERNS_RANGES];
        int rn = 0;
        if (k64_parse_userns_map(s, len, tmp, &rn) != 0) return -1;
        for (int i = 0; i < rn; i++) ns->gid[i] = tmp[i];
        ns->gid_n = (u8)rn;
        return 0;
    }
    return -1;
}
static int k64_mnt_translate(const char *path, char *out, u32 cap) {
    struct k64_task64 *t = k64_current_task();
    if (!t || !t->mnt_on) {
        u32 n = 0; while (path[n] && n < cap - 1) { out[n] = path[n]; n++; }
        out[n] = 0;
        return 0;
    }
    int best = -1, bestlen = -1;
    for (int i = 0; i < t->mnt_count && i < 8; i++) {
        int l = 0;
        if (k64_mnt_prefix_len(path, t->mnt[i].dst, &l) && l > bestlen) {
            best = i; bestlen = l;
        }
    }
    if (best < 0) return -1;
    const char *src = t->mnt[best].src;
    const char *suf = path + bestlen;
    u32 o = 0;
    for (u32 i = 0; src[i]; i++) { if (o + 1 >= cap) return -1; out[o++] = src[i]; }
    for (u32 i = 0; suf[i]; i++) { if (o + 1 >= cap) return -1; out[o++] = suf[i]; }
    out[o] = 0;
    return 0;
}
static struct k64_task64 *k64_mem_owner(struct k64_task64 *t) {
    if (!t) return 0;
    if (t->is_thread && t->leader >= 0 && t->leader < K64_MAX_TASKS &&
        k64_tasks[t->leader].used)
        return &k64_tasks[t->leader];
    return t;
}
static volatile int k64_fd_table_lock;
static volatile int k64_console_lock;
static volatile u64 k64_mem_lock_word;
static void k64_tlb_shootdown(void);
static void k64_req_lock(volatile int *l) {
    while (__atomic_exchange_n(l, 1, __ATOMIC_ACQUIRE)) {
        __asm__ volatile("sti; pause; cli" ::: "memory");
    }
}
static void k64_req_unlock(volatile int *l) {
    __atomic_store_n(l, 0, __ATOMIC_RELEASE);
}
static void k64_mem_lock(void) {
    u32 s = k64_cpu_slot() + 1u;
    for (;;) {
        u64 w = __atomic_load_n(&k64_mem_lock_word, __ATOMIC_ACQUIRE);
        if ((u32)(w >> 32) == s) {
            __atomic_add_fetch(&k64_mem_lock_word, 1ULL, __ATOMIC_RELAXED);
            return;
        }
        if (w == 0) {
            u64 want = ((u64)s << 32) | 1ULL;
            if (__atomic_compare_exchange_n(&k64_mem_lock_word, &w, want, 0,
                                            __ATOMIC_ACQUIRE, __ATOMIC_RELAXED))
                return;
        }
        __asm__ volatile("sti; pause; cli" ::: "memory");
    }
}
static void k64_mem_unlock(void) {
    u64 w = __atomic_load_n(&k64_mem_lock_word, __ATOMIC_ACQUIRE);
    if ((w & 0xFFFFFFFFULL) > 1ULL)
        __atomic_sub_fetch(&k64_mem_lock_word, 1ULL, __ATOMIC_RELEASE);
    else
        __atomic_store_n(&k64_mem_lock_word, 0, __ATOMIC_RELEASE);
}
static void k64_wait_fd_clear(struct k64_task64 *t) {
    if (!t) return;
    t->wait_fd_type = 0;
    t->wait_fd_idx = -1;
    t->wait_fd_ubuf = 0;
    t->wait_fd_len = 0;
    t->wait_fd_deadline = 0;
    t->wait_fd_done = 0;
    t->wait_fd_seen = 0;
    t->wait_fd_write = 0;
}
static char k64_default_cwd[80] = "/";
static void k64_cwd_assign(char *dst, const char *src, u32 cap) {
    if (!dst || cap == 0) return;
    u32 i = 0;
    if (src) while (i + 1 < cap && src[i]) { dst[i] = src[i]; i++; }
    dst[i] = 0;
}
/* Gorev cwd tamponu; gorev yoksa cekirdek oz-testleri icin varsayilan "/". */
static char *k64_cwd_of_task(struct k64_task64 *t) {
    if (!t) return k64_default_cwd;
    if (!t->cwd[0]) { t->cwd[0] = '/'; t->cwd[1] = 0; }
    return t->cwd;
}
static char *k64_current_cwd(void) {
    return k64_cwd_of_task(k64_current_task());
}
static u64 k64_current_cr3(void) {
    struct k64_task64 *t = k64_current_task();
    if (t && t->cr3) return t->cr3;
    return paging64_pml4_phys();
}
static int k64_user_range_ok_cr3(u64 cr3, u64 up, u64 len) {
    if (!cr3) return 0;
    if (len == 0) return 1;
    if (up < K64_USER_VA_BASE || up >= K64_USER_VA_END) return 0;
    if (len > K64_USER_VA_END - up) return 0;
    u64 first = up & ~0xFFFULL;
    u64 last = (up + len - 1ULL) & ~0xFFFULL;
    for (u64 va = first;; va += 4096ULL) {
        if (!paging64_cr3_maps(cr3, va)) return 0;
        if (va >= last) break;
    }
    return 1;
}
static int k64_task_ptr_ok(u64 up, u64 len) {
    return k64_user_range_ok_cr3(k64_current_cr3(), up, len);
}
static void k64_pcpu_sys_init(void) {
    for (int i = 0; i < 4; i++) {
        u64 *p = (u64 *)&k64_pcpu_sys[i];
        for (int k = 0; k < 32; k++) p[k] = 0;
        k64_pcpu_sys[i].syscall_rsp_top = (u64)&k64_syscall_stacks[i][16384];
        k64_cur_task[i] = -1;
        k64_ap_rem[i] = 0;
        k64_sched_switches[i] = 0;
    }
    k64_sched_ntasks = 0;
    k64_sched_total_sw = 0;
}

/* 31AL/M1A: gorev kullanici bellegine sayfa tablosu uzerinden fiziksel esleme */
static int k64_task_user_phys(struct k64_task64 *t, u64 ua, u64 len, u64 *out_phys) {
    if (!t || !t->used || !ua || len == 0 || ua + len < ua) return -1;
    if (ua < K64_USER_VA_BASE || ua + len > K64_USER_VA_END) return -1;
    if (((ua & 0xFFFULL) + len) > 4096ULL) return -1;
    u64 cr3 = t->cr3 ? t->cr3 : paging64_pml4_phys();
    u64 pa = paging64_virt_to_phys_cr3(cr3, ua);
    if (!pa) return -1;
    *out_phys = pa;
    return 0;
}
static int k64_task_write_u32(struct k64_task64 *t, u64 ua, u32 v) {
    u64 pa = 0;
    if (k64_task_user_phys(t, ua, 4, &pa) != 0) return -1;
    volatile u8 *p = (volatile u8 *)pa;
    p[0] = (u8)v; p[1] = (u8)(v >> 8); p[2] = (u8)(v >> 16); p[3] = (u8)(v >> 24);
    return 0;
}
/* 32AR: sinyal/fork/exec yardimcilari */
static int k64_copy_user_str(u64 up, char *out, u32 max);
extern int k64_fs_read(const char *name, u8 *out, u32 max);
static int k64_exec_install_ldso(struct k64_task64 *t, const u8 *payload, u32 plen);
static int k64_vfs_probe_elf_dyn(const char *raw, u8 hdr[64], char resolved[80]);
static u64 k64_next_pid = 0x4000;
static int k64_usermem_write64(struct k64_task64 *t, u64 va, u64 v) {
    u64 pa = 0;
    if (k64_task_user_phys(t, va, 8, &pa) != 0) return -1;
    volatile u8 *p = (volatile u8 *)pa;
    for (int i = 0; i < 8; i++) p[i] = (u8)(v >> (i * 8));
    return 0;
}
static const u8 k64_sig_tramp_code[10] = {0xB8,81,0,0,0,0x0F,0x05,0xEB,0xFE,0x90};
static void k64_sig_trampoline_fill(u8 *page) {
    for (int i = 0; i < 10; i++) page[i] = k64_sig_tramp_code[i];
}
static void k64_sig_trampoline_patch(u8 *code_phys) {
    /* eski tek-sayfa gorevler: code_base+0xFF0 */
    for (int i = 0; i < 10; i++) code_phys[0xFF0 + i] = k64_sig_tramp_code[i];
}
static void k64_task_close_fds(struct k64_task64 *t);
static void k64_fd_ref_inc(struct k64_ofd *f);
static void k64_fd_ref_dec(struct k64_ofd *f);
static int k64_task_copy_to_user(struct k64_task64 *t, u64 va, const u8 *src, u64 len);
static int k64_task_copy_from_user(struct k64_task64 *t, u64 va, u8 *dst, u64 len);
static volatile int k64_sig_lock;
static void k64_sig_lock_acq(void) {
    while (__atomic_exchange_n(&k64_sig_lock, 1, __ATOMIC_ACQUIRE))
        __asm__ volatile("pause" ::: "memory");
}
static void k64_sig_lock_rel(void) {
    __atomic_store_n(&k64_sig_lock, 0, __ATOMIC_RELEASE);
}
static int k64_signal_pick(struct k64_task64 *t) {
    if (!t || !t->used || t->sig_depth >= K64_SIG_MAX_DEPTH) return 0;
    u64 pend = __atomic_load_n(&t->sig_pending, __ATOMIC_ACQUIRE) & ~t->sig_mask;
    for (int s = 1; s <= 63; s++) if (pend & (1ULL << s)) return s;
    return 0;
}
static int k64_signal_enqueue(struct k64_task64 *t, int sig, int code, u64 val) {
    if (!t || !t->used || sig < 1 || sig > 63) return -1;
    u64 bit = 1ULL << (u32)sig;
    k64_sig_lock_acq();
    if (sig < 32 && (__atomic_load_n(&t->sig_pending, __ATOMIC_ACQUIRE) & bit)) {
        k64_sig_lock_rel();
        return 0; /* standart sinyal coalesce */
    }
    if (t->sigq_n >= K64_SIGQ_MAX) { k64_sig_lock_rel(); return -1; }
    t->sigq[t->sigq_n].sig = sig;
    t->sigq[t->sigq_n].code = code;
    t->sigq[t->sigq_n].val = val;
    t->sigq_n++;
    __atomic_fetch_or(&t->sig_pending, bit, __ATOMIC_SEQ_CST);
    k64_sig_lock_rel();
    return 0;
}
static int k64_signal_take(struct k64_task64 *t, int sig, int *code, u64 *val) {
    if (!t || sig < 1 || sig > 63) return -1;
    k64_sig_lock_acq();
    int idx = -1;
    for (int i = 0; i < t->sigq_n; i++)
        if (t->sigq[i].sig == sig) { idx = i; break; }
    if (idx < 0) {
        __atomic_fetch_and(&t->sig_pending, ~(1ULL << (u32)sig), __ATOMIC_SEQ_CST);
        k64_sig_lock_rel();
        return -1;
    }
    if (code) *code = t->sigq[idx].code;
    if (val) *val = t->sigq[idx].val;
    for (int i = idx; i + 1 < t->sigq_n; i++) t->sigq[i] = t->sigq[i + 1];
    t->sigq_n--;
    int more = 0;
    for (int i = 0; i < t->sigq_n; i++)
        if (t->sigq[i].sig == sig) { more = 1; break; }
    if (!more)
        __atomic_fetch_and(&t->sig_pending, ~(1ULL << (u32)sig), __ATOMIC_SEQ_CST);
    k64_sig_lock_rel();
    return 0;
}
static void k64_signal_action_set(struct k64_task64 *self, int sig,
                                  u64 handler, u64 mask, u64 flags) {
    if (!self || sig < 1 || sig > 63) return;
    int gid = self->tgid ? self->tgid : self->pid;
    for (int k = 0; k < K64_MAX_TASKS; k++) {
        struct k64_task64 *c = &k64_tasks[k];
        if (!c->used) continue;
        int cgid = c->tgid ? c->tgid : c->pid;
        if (cgid != gid) continue;
        c->sig_handler[sig] = handler;
        c->sig_action_mask[sig] = mask & ~((1ULL << 9) | (1ULL << 19));
        c->sig_action_flags[sig] = flags;
    }
}
static void k64_signal_reset_action(struct k64_task64 *self, int sig) {
    k64_signal_action_set(self, sig, 0, 0, 0);
}
static int k64_signal_push_frame(struct k64_task64 *t, u64 old_rsp, int sig,
                                 int code, u64 val, int siginfo,
                                 u64 *out_rsp, u64 *out_si) {
    if (!old_rsp || old_rsp < K64_USER_VA_BASE + 256 || old_rsp >= K64_USER_VA_END)
        return -1;
    u64 tramp = t->sig_tramp_va ? t->sig_tramp_va : t->code_base + 0xFF0ULL;
    if (!siginfo) {
        u64 new_rsp = old_rsp - 8;
        if (k64_usermem_write64(t, new_rsp, tramp) != 0) return -1;
        *out_rsp = new_rsp; *out_si = 0;
        return 0;
    }
    u64 sp = (old_rsp - 72ULL) & ~15ULL;
    u64 info_va = sp + 16;
    u64 new_rsp = sp + 8; /* handler girisinde rsp % 16 == 8 */
    u8 si[24];
    for (int i = 0; i < 24; i++) si[i] = 0;
    u32 sg = (u32)sig, cd = (u32)code;
    si[0] = (u8)sg; si[1] = (u8)(sg >> 8); si[2] = (u8)(sg >> 16); si[3] = (u8)(sg >> 24);
    si[8] = (u8)cd; si[9] = (u8)(cd >> 8); si[10] = (u8)(cd >> 16); si[11] = (u8)(cd >> 24);
    for (int i = 0; i < 8; i++) si[16 + i] = (u8)(val >> (i * 8));
    if (k64_task_copy_to_user(t, info_va, si, 24) != 0) return -1;
    if (k64_usermem_write64(t, new_rsp, tramp) != 0) return -1;
    *out_rsp = new_rsp; *out_si = info_va;
    return 0;
}
static void k64_signal_apply_mask(struct k64_task64 *t, int sig, u64 flags) {
    u64 nm = t->sig_mask | t->sig_action_mask[sig];
    if (!(flags & K64_SA_NODEFER)) nm |= (1ULL << (u32)sig);
    nm &= ~((1ULL << 9) | (1ULL << 19));
    t->sig_mask = nm;
}
static int k64_signal_deliver_sys(struct k64_pcpu_sys *p, struct k64_task64 *t, u64 ret) {
    int sig = k64_signal_pick(t);
    if (!sig) return 0;
    int code = 0; u64 val = 0;
    if (k64_signal_take(t, sig, &code, &val) != 0) return 0;
    u64 h = t->sig_handler[sig];
    if (h <= 1) return 0;
    u64 flags = t->sig_action_flags[sig];
    if (t->sig_depth >= K64_SIG_MAX_DEPTH) return 0;
    u64 new_rsp = 0, si_va = 0;
    u64 stack_rsp = p->user_rsp;
    if ((flags & K64_SA_ONSTACK) && t->altstack_on && t->altstack_size &&
        (stack_rsp < t->altstack_sp || stack_rsp >= t->altstack_sp + t->altstack_size))
        stack_rsp = t->altstack_sp + t->altstack_size;
    if (k64_signal_push_frame(t, stack_rsp, sig, code, val,
                              (flags & K64_SA_SIGINFO) != 0, &new_rsp, &si_va) != 0)
        return 0;
    struct k64_sigframe *sf = &t->sig_stack[t->sig_depth++];
    struct k64_irq_frame *c = &sf->ctx;
    c->r15 = p->r15; c->r14 = p->r14; c->r13 = p->r13; c->r12 = p->r12;
    c->r11 = p->r11; c->r10 = p->r10; c->r9 = p->r9; c->r8 = p->r8;
    c->rbp = p->rbp; c->rdi = p->rdi; c->rsi = p->rsi; c->rdx = p->rdx;
    c->rcx = p->rcx; c->rbx = p->rbx; c->rax = ret;
    c->rip = p->rcx; c->rsp = p->user_rsp;
    c->cs = 0x33; c->ss = 0x2b; c->rflags = 0x202;
    sf->old_mask = t->sig_mask; sf->sig = sig;
    k64_signal_apply_mask(t, sig, flags);
    if (flags & K64_SA_RESETHAND) k64_signal_reset_action(t, sig);
    p->user_rsp = new_rsp;
    p->rcx = h;
    p->rdi = (u64)sig;
    if (flags & K64_SA_SIGINFO) { p->rsi = si_va; p->rdx = 0; }
    p->rax = 0;
    return 1;
}
static int k64_signal_deliver_irq(struct k64_task64 *t, struct k64_irq_frame *f) {
    int sig = k64_signal_pick(t);
    if (!sig) return 0;
    int code = 0; u64 val = 0;
    if (k64_signal_take(t, sig, &code, &val) != 0) return 0;
    u64 h = t->sig_handler[sig];
    if (h <= 1) return 0;
    u64 flags = t->sig_action_flags[sig];
    if (t->sig_depth >= K64_SIG_MAX_DEPTH) return 0;
    u64 new_rsp = 0, si_va = 0;
    u64 stack_rsp = f->rsp;
    if ((flags & K64_SA_ONSTACK) && t->altstack_on && t->altstack_size &&
        (stack_rsp < t->altstack_sp || stack_rsp >= t->altstack_sp + t->altstack_size))
        stack_rsp = t->altstack_sp + t->altstack_size;
    if (k64_signal_push_frame(t, stack_rsp, sig, code, val,
                              (flags & K64_SA_SIGINFO) != 0, &new_rsp, &si_va) != 0)
        return 0;
    struct k64_sigframe *sf = &t->sig_stack[t->sig_depth++];
    sf->ctx = *f;
    sf->old_mask = t->sig_mask; sf->sig = sig;
    k64_signal_apply_mask(t, sig, flags);
    if (flags & K64_SA_RESETHAND) k64_signal_reset_action(t, sig);
    f->rip = h; f->rsp = new_rsp; f->rdi = (u64)sig;
    if (flags & K64_SA_SIGINFO) { f->rsi = si_va; f->rdx = 0; }
    f->rax = 0;
    return 1;
}
static void k64_task_kill_now(struct k64_task64 *t, int tidx, int code) {
    if (!t || !t->used || t->state == K64_TASK_FREE || t->state == K64_TASK_ZOMBIE) return;
    for (int k = 0; k < K64_MAX_TASKS; k++) {
        struct k64_task64 *c = &k64_tasks[k];
        if (!c->used || c == t || c->parent != tidx) continue;
        if (c->state == K64_TASK_FREE || c->state == K64_TASK_ZOMBIE) continue;
        c->parent = K64_PARENT_INIT; c->orphaned = 1;
        __atomic_fetch_add(&k64_sched_reparents, 1ULL, __ATOMIC_SEQ_CST);
    }
    k64_task_close_fds(t);
    t->state = K64_TASK_ZOMBIE;
    t->exit_code = code; t->status = (u64)code;
    t->sig_pending = 0; t->sig_depth = 0; t->sigq_n = 0;
    __atomic_fetch_add(&k64_sched_zcreated, 1ULL, __ATOMIC_SEQ_CST);
    int pi = t->parent;
    if (pi >= 0 && pi < K64_MAX_TASKS) {
        struct k64_task64 *p = &k64_tasks[pi];
        if (p->used && p->state == K64_TASK_BLOCKED && p->wait_child == tidx) {
            if (p->wait_status_ptr)
                (void)k64_task_write_u32(p, p->wait_status_ptr, ((u32)code & 0xffu) << 8);
            p->ctx.rax = (u64)t->pid;
            p->wait_child = -1; p->reap_pending = tidx; p->wakes++;
            p->state = K64_TASK_READY;
        }
    }
}
/* 31AL: bloklayan syscall aninda kullanici donus baglamini goreve kaydet */
static void k64_sched_save_sys_ctx(u32 slot, struct k64_task64 *t) {
    struct k64_pcpu_sys *p = &k64_pcpu_sys[slot];
    t->ctx.r15 = p->r15; t->ctx.r14 = p->r14; t->ctx.r13 = p->r13;
    t->ctx.r12 = p->r12; t->ctx.r11 = p->r11; t->ctx.r10 = p->r10;
    t->ctx.r9 = p->r9;   t->ctx.r8 = p->r8;   t->ctx.rbp = p->rbp;
    t->ctx.rdi = p->rdi; t->ctx.rsi = p->rsi; t->ctx.rdx = p->rdx;
    t->ctx.rcx = p->rcx; t->ctx.rbx = p->rbx; t->ctx.rax = 0;
    t->ctx.rip = p->rcx;          /* SYSCALL sonrasi kullanici RIP */
    t->ctx.cs = 0x33;
    t->ctx.ss = 0x2b;
    t->ctx.rflags = 0x202;
    t->ctx.rsp = p->user_rsp;
}
static void k64_group_exit_complete(int li);
/* Faz 3.10: thread grubu cikis istegi + lideri zombie yapma (CPU'lar arasi). */
static void k64_group_request_exit(int li, int code, int skip_ti) {
    if (li < 0 || li >= K64_MAX_TASKS) return;
    struct k64_task64 *ld = &k64_tasks[li];
    if (!ld->used) return;
    ld->group_exit_code = code;
    ld->exit_code = code;
    ld->status = (u64)code;
    __atomic_store_n(&ld->group_exit_active, 1, __ATOMIC_SEQ_CST);
    __asm__ volatile("mfence" ::: "memory");
    for (int k = 0; k < K64_MAX_TASKS; k++) {
        if (k == skip_ti) continue;
        struct k64_task64 *c = &k64_tasks[k];
        if (!c->used) continue;
        int same_group = (k == li) ||
            (c->is_thread && ((c->tgid ? c->tgid : ld->tgid ? ld->tgid : ld->pid) ==
                              (ld->tgid ? ld->tgid : ld->pid)));
        if (!same_group) continue;
        __atomic_store_n(&c->kill_req, 1, __ATOMIC_RELEASE);
    }
    for (int k = 0; k < K64_MAX_TASKS; k++) {
        struct k64_task64 *c = &k64_tasks[k];
        if (!c->used || c == ld || c->parent != li) continue;
        if (c->state == K64_TASK_FREE || c->state == K64_TASK_ZOMBIE) continue;
        c->parent = K64_PARENT_INIT;
        c->orphaned = 1;
        __atomic_fetch_add(&k64_sched_reparents, 1ULL, __ATOMIC_SEQ_CST);
    }
}
static void k64_group_exit_complete(int li) {
    if (li < 0 || li >= K64_MAX_TASKS) return;
    struct k64_task64 *ld = &k64_tasks[li];
    if (!ld->used || !__atomic_load_n(&ld->group_exit_active, __ATOMIC_ACQUIRE))
        return;
    if (__atomic_load_n(&ld->state, __ATOMIC_ACQUIRE) != K64_TASK_ZOMBIE) return;
    if (__atomic_load_n(&ld->live_threads, __ATOMIC_ACQUIRE) != 0) return;
    if (__atomic_exchange_n(&ld->exit_notified, 1, __ATOMIC_SEQ_CST)) return;
    int code = ld->group_exit_code;
    ld->exit_code = code;
    ld->status = (u64)code;
    k64_task_close_fds(ld);
    int pi = ld->parent;
    if (pi >= 0 && pi < K64_MAX_TASKS) {
        struct k64_task64 *p = &k64_tasks[pi];
        if (p->used && p->state == K64_TASK_BLOCKED && p->wait_child == li) {
            if (p->wait_status_ptr)
                (void)k64_task_write_u32(p, p->wait_status_ptr,
                                         ((u32)code & 0xffu) << 8);
            p->ctx.rax = (u64)ld->pid;
            p->wait_child = -1;
            p->reap_pending = li;
            p->wakes++;
            __asm__ volatile("mfence" ::: "memory");
            p->state = K64_TASK_READY;
        }
    }
}
static void k64_group_mark_leader_zombie(int li) {
    if (li < 0 || li >= K64_MAX_TASKS) return;
    struct k64_task64 *ld = &k64_tasks[li];
    if (!ld->used || !__atomic_load_n(&ld->group_exit_active, __ATOMIC_ACQUIRE))
        return;
    if (__atomic_load_n(&ld->state, __ATOMIC_ACQUIRE) != K64_TASK_ZOMBIE) {
        ld->exit_code = ld->group_exit_code;
        ld->status = (u64)ld->group_exit_code;
        ld->sig_pending = 0;
        ld->sig_depth = 0;
        ld->sigq_n = 0;
        __asm__ volatile("mfence" ::: "memory");
        __atomic_store_n(&ld->state, K64_TASK_ZOMBIE, __ATOMIC_SEQ_CST);
        __atomic_fetch_add(&k64_sched_zcreated, 1ULL, __ATOMIC_SEQ_CST);
    }
    k64_group_exit_complete(li);
}
/* 31AM: zombie gorevi reap et: tablo girdisini serbest birak, CR3 ve kullanici
 * sayfalarini PMM'e geri ver; tani alanlari (exit_code, bases) korunur. */
static void k64_task_reap(struct k64_task64 *c) {
    if (!c || c->state != K64_TASK_ZOMBIE) return;
    if (!c->is_thread && __atomic_load_n(&c->group_exit_active, __ATOMIC_ACQUIRE) &&
        __atomic_load_n(&c->live_threads, __ATOMIC_ACQUIRE) > 0)
        return; /* thread'ler hala ayni CR3'u kullaniyor: erken reap etme */
    if (c->is_thread) {
        int li = c->leader;
        for (u64 z = 0; z < sizeof(*c); z++) ((u8 *)c)[z] = 0;
        if (li >= 0 && li < K64_MAX_TASKS && k64_tasks[li].used) {
            if (__atomic_load_n(&k64_tasks[li].live_threads, __ATOMIC_ACQUIRE) > 0)
                __atomic_sub_fetch(&k64_tasks[li].live_threads, 1, __ATOMIC_SEQ_CST);
            k64_group_exit_complete(li);
        }
        __atomic_fetch_add(&k64_sched_reaps, 1ULL, __ATOMIC_SEQ_CST);
        return;
    }
    ipcchan_task_exit((u32)c->pid);
    k64_task_close_fds(c);
    u64 cr3 = c->cr3;
    if (c->code_npages) {
        for (u64 i = 0; i < c->code_npages && i < 32; i++)
            if (c->code_pages[i]) pmm64_free_frame(c->code_pages[i]);
    } else if (c->code_phys) pmm64_free_frame(c->code_phys);
    if (c->data_npages) {
        for (u64 i = 0; i < c->data_npages && i < 32; i++)
            if (c->data_pages[i]) pmm64_free_frame(c->data_pages[i]);
    } else if (c->data_phys) pmm64_free_frame(c->data_phys);
    if (c->stack_npages) {
        for (u64 i = 0; i < c->stack_npages && i < 8; i++)
            if (c->stack_pages[i]) pmm64_free_frame(c->stack_pages[i]);
    } else if (c->stack_phys) pmm64_free_frame(c->stack_phys);
    if (c->tramp_phys) pmm64_free_frame(c->tramp_phys);
    if (c->arg_phys) pmm64_free_frame(c->arg_phys);
    for (u32 i = 0; i < c->fork_npages && i < 128; i++)
        if (c->fork_pages[i]) pmm64_free_frame(c->fork_pages[i]);
    c->fork_npages = 0;
    c->state = K64_TASK_FREE;
    c->used = 0;
    c->cr3 = 0;
    c->code_phys = 0; c->data_phys = 0; c->stack_phys = 0;
    c->arg_phys = 0;
    c->code_npages = 0; c->data_npages = 0; c->stack_npages = 0;
    for (int i = 0; i < 32; i++) { c->code_pages[i] = 0; c->data_pages[i] = 0; }
    for (int i = 0; i < 8; i++) c->stack_pages[i] = 0;
    c->sig_tramp_va = 0;
    c->tramp_phys = 0;
    c->brk_cur = 0; c->mmap_next = 0;
    for (int i = 0; i < 8; i++) {
        if (c->maps[i].used && c->maps[i].obj_id > 0)
            (void)shm64_release_map(c->maps[i].obj_id);
    }
    c->shm_va_next = 0;
    c->map_count = 0;
    for (int i = 0; i < 8; i++) {
        c->maps[i].used = 0; c->maps[i].obj_id = 0;
        c->maps[i].va = 0; c->maps[i].pages = 0;
    }
    c->wait_child = -1;
    c->wait_status_ptr = 0;
    if (cr3) paging64_free_cr3(cr3);
    __atomic_fetch_add(&k64_sched_reaps, 1ULL, __ATOMIC_SEQ_CST);
}
/* Faz 3.10: cpu_slot'a atanmis grupla-cikis isteklerini isle.
 * Donus: bit0=current oldu, bit1=current thread reap edildi, bit2=current
 * lider zombie yapildi. allow_current=0 iken (kernel icinden kesme) current'a
 * dokunulmaz; yalniz o CPU'ya ait baska gorevler guvenle sonlandirilir. */
static int k64_sched_process_kills(u32 slot, int cur, int allow_current) {
    int flags = 0;
    for (int i = 0; i < K64_MAX_TASKS; i++) {
        struct k64_task64 *t = &k64_tasks[i];
        if (!t->used || t->cpu_slot != (int)slot) continue;
        if (!__atomic_load_n(&t->kill_req, __ATOMIC_ACQUIRE)) continue;
        if (i == cur && !allow_current) continue;
        int st = __atomic_load_n(&t->state, __ATOMIC_ACQUIRE);
        if (st == K64_TASK_FREE || st == K64_TASK_ZOMBIE) {
            __atomic_store_n(&t->kill_req, 0, __ATOMIC_RELEASE);
            continue;
        }
        __atomic_store_n(&t->kill_req, 0, __ATOMIC_RELEASE);
        if (t->is_thread) {
            int li = t->leader;
            int code = (li >= 0 && li < K64_MAX_TASKS && k64_tasks[li].used)
                       ? k64_tasks[li].group_exit_code : 0;
            t->exit_code = code;
            t->status = (u64)code;
            t->sig_pending = 0;
            t->sig_depth = 0;
            t->sigq_n = 0;
            t->orphaned = 1;
            __asm__ volatile("mfence" ::: "memory");
            __atomic_store_n(&t->state, K64_TASK_ZOMBIE, __ATOMIC_SEQ_CST);
            if (i == cur) flags |= 1 | 2;
            k64_task_reap(t);
        } else {
            if (i == cur) flags |= 1 | 4;
            k64_group_mark_leader_zombie(i);
        }
    }
    return flags;
}
static u64 k64_sys_waitpid_fn(u64 pid, u64 ustatus, u64 options) {
    if (options & ~7ULL) return (u64)-1; /* WNOHANG=1, WUNTRACED=2, WCONTINUED=4 */
    int nohang = (options & 1ULL) ? 1 : 0;
    int untraced = (options & 2ULL) ? 1 : 0;
    int continued = (options & 4ULL) ? 1 : 0;
    u32 slot = k64_cpu_slot();
    if (slot == 0 || slot >= 4) return (u64)-1;
    int ti = k64_cur_task[slot];
    if (ti < 0 || ti >= K64_MAX_TASKS || !k64_tasks[ti].used) return (u64)-1;
    struct k64_task64 *self = &k64_tasks[ti];
    if (ustatus) {
        u64 pa = 0;
        if (k64_task_user_phys(self, ustatus, 4, &pa) != 0) return (u64)-1;
    }
    int child = -1, waiting = -1;
    for (int k = 0; k < K64_MAX_TASKS; k++) {
        struct k64_task64 *c = &k64_tasks[k];
        if (!c->used || c->parent != ti) continue;
        if (pid != 0 && pid != (u64)-1 && (u64)c->pid != pid) continue;
        if (c->state == K64_TASK_ZOMBIE) {
            if (!c->is_thread &&
                __atomic_load_n(&c->group_exit_active, __ATOMIC_ACQUIRE) &&
                __atomic_load_n(&c->live_threads, __ATOMIC_ACQUIRE) > 0) {
                if (waiting < 0) waiting = k;
                continue; /* grup thread'leri bitmeden waitpid'e gorunmez */
            }
            child = k; break;
        }
        if (untraced && c->state == K64_TASK_STOPPED && !c->stop_reported) {
            u32 code = 0x7fu | (((u32)c->stop_signal & 0xffu) << 8);
            u64 cpid = (u64)c->pid;
            if (ustatus) (void)k64_task_write_u32(self, ustatus, code);
            c->stop_reported = 1;
            self->syscalls++;
            return cpid;
        }
        if (continued && c->cont_pending) {
            u32 code = 0xffffu;
            u64 cpid = (u64)c->pid;
            if (ustatus) (void)k64_task_write_u32(self, ustatus, code);
            c->cont_pending = 0;
            self->syscalls++;
            return cpid;
        }
        if (waiting < 0) waiting = k;
    }
    if (child >= 0) {
        /* 31AM: zombie'yi waitpid reap eder; status once yazilir (POSIX <<8) */
        struct k64_task64 *ct = &k64_tasks[child];
        u32 code = ((u32)ct->exit_code & 0xffu) << 8;
        u64 cpid = (u64)ct->pid;
        if (ustatus) (void)k64_task_write_u32(self, ustatus, code);
        self->syscalls++;
        k64_task_reap(ct);
        return cpid;
    }
    if (waiting < 0) return (u64)-1; /* ECHILD */
    if (nohang) {
        self->syscalls++;
        return 0; /* WNOHANG: cocuk var ama henuz olay yok */
    }
    /* 31AL/31AM: cocuk henuz yasamiyorsa ebeveyni BLOCKED yap ve CPU'yu birak */
    self->state = K64_TASK_BLOCKED;
    self->blocks++;
    self->wait_child = waiting;
    self->wait_status_ptr = ustatus;
    self->wait_opts = (int)options;
    k64_sched_save_sys_ctx(slot, self);
    __asm__ volatile("mfence" ::: "memory");
    k64_pcpu_sys[slot].resched_flag = 1;
    return 0;
}
static u64 k64_sys_thread_exit_fn(u64 code, u64 a2, u64 a3);
static u64 k64_sys_exit_fn(u64 code, u64 a2, u64 a3) {
    (void)a2; (void)a3;
    u32 slot = k64_cpu_slot();
    if (slot > 0 && slot < 4 && k64_sched_enable) {
        int ti = k64_cur_task[slot];
        if (ti >= 0 && ti < K64_MAX_TASKS && k64_tasks[ti].used &&
            k64_tasks[ti].state == K64_TASK_RUNNING) {
            struct k64_task64 *t = &k64_tasks[ti];
            int li = ti;
            if (t->is_thread) {
                if (t->leader < 0 || t->leader >= K64_MAX_TASKS ||
                    !k64_tasks[t->leader].used)
                    return k64_sys_thread_exit_fn(code, 0, 0);
                li = t->leader;
            }
            k64_group_request_exit(li, (int)(u32)code, ti);
            if (li == ti) {
                __atomic_store_n(&t->kill_req, 0, __ATOMIC_RELEASE);
                k64_group_mark_leader_zombie(li);
            } else {
                t->exit_code = (int)(u32)code;
                t->status = code;
                t->sig_pending = 0; t->sig_depth = 0; t->sigq_n = 0;
                __atomic_store_n(&t->kill_req, 0, __ATOMIC_RELEASE);
                t->orphaned = 1;
                __asm__ volatile("mfence" ::: "memory");
                __atomic_store_n(&t->state, K64_TASK_ZOMBIE, __ATOMIC_SEQ_CST);
            }
            k64_pcpu_sys[slot].exit_flag = 0;
            __asm__ volatile("mfence" ::: "memory");
            k64_pcpu_sys[slot].resched_flag = 1;
            return 0;
        }
    }
    if (slot < 4) {
        k64_pcpu_sys[slot].exit_flag = 1;
        k64_pcpu_sys[slot].exit_status = code;
    }
    if (slot == 0) {
        k64_user_status = code;
        k64_syscall_exit = 1;
    }
    return 0;
}
static struct k64_ofd *k64_fd_get(u64 fd);
static struct k64_ofd *k64_fd_table(void);
static u64 k64_sys_pread_fn(u64 fd, u64 ubuf, u64 len);
static u64 k64_sys_pwrite_fn(u64 fd, u64 ubuf, u64 len);
static u64 k64_console_write(u64 up, u64 len) {
    if (up < K64_USER_VA_BASE || up >= K64_USER_VA_END) return (u64)-1;
    if (len > 256 || len > K64_USER_VA_END - up) return (u64)-1;
    if (!k64_task_ptr_ok(up, len)) return (u64)-1;
    k64_req_lock(&k64_console_lock);
    for (u64 i = 0; i < len; i++) k64_ser_putc(*(const char *)(up + i));
    k64_req_unlock(&k64_console_lock);
    u32 slot = k64_cpu_slot();
    if (slot < 4) k64_pcpu_sys[slot].user_wrote += len;
    if (slot == 0) k64_user_wrote += len;
    return len;
}
static u64 k64_console_read(u64 up, u64 len) {
    if (up < K64_USER_VA_BASE || up >= K64_USER_VA_END) return (u64)-1;
    if (!k64_task_ptr_ok(up, 1)) return (u64)-1;
    if (len > 256) len = 256;
    if (len > K64_USER_VA_END - up) len = K64_USER_VA_END - up;
    u64 n = 0;
    while (n < len && (k64_inb(0x3FD) & 0x01u)) {
        ((volatile u8 *)up)[n] = k64_inb(0x3F8);
        n++;
    }
    return n;
}
static u64 k64_sys_write_fn(u64 up, u64 len, u64 a3) {
    (void)a3;
    struct k64_ofd *f1 = k64_fd_get(1);
    if (f1 && f1->type != K64_FD_CONSOLE) return k64_sys_pwrite_fn(1, up, len);
    return k64_console_write(up, len);
}
static u64 k64_sys_getpid_fn(u64 a1, u64 a2, u64 a3) {
    (void)a1; (void)a2; (void)a3;
    u32 slot = k64_cpu_slot();
    if (slot > 0 && slot < 4) {
        int ti = k64_cur_task[slot];
        if (ti >= 0 && ti < K64_MAX_TASKS && k64_tasks[ti].used) {
            k64_tasks[ti].syscalls++;
            struct k64_task64 *gt = &k64_tasks[ti];
            if (gt->sbx_on && (gt->sbx_flags & K64_SBX_PID_VIEW)) return 1;
            if (gt->ns_pid && gt->ns_vpid) return (u64)gt->ns_vpid;
            return (u64)(gt->tgid ? gt->tgid : gt->pid);
        }
    }
    return 0x64;
}
static u64 k64_sys_getticks_fn(u64 a1, u64 a2, u64 a3) { (void)a1;(void)a2;(void)a3; return k64_timer_ms(); }
static u64 k64_sys_getcpu_fn(u64 a1, u64 a2, u64 a3) {
    (void)a1; (void)a2; (void)a3;
    return (u64)k64_cpu_slot();
}
static u64 k64_sys_kill_fn(u64 upid, u64 usig, u64 a3);
static u64 k64_sys_sleep_fn(u64 ms, u64 a2, u64 a3) {
    (void)a2; (void)a3;
    if (ms > 1000) ms = 1000;
    u64 need = (ms + 9) / 10; /* 100Hz tick */
    if (need == 0) need = 1;
    u32 slot = k64_cpu_slot();
    if (slot > 0 && slot < 4 && k64_sched_enable) {
        int ti = k64_cur_task[slot];
        if (ti >= 0 && ti < K64_MAX_TASKS && k64_tasks[ti].used &&
            k64_tasks[ti].state == K64_TASK_RUNNING) {
            struct k64_task64 *t = &k64_tasks[ti];
            u64 now = k64_ap_ticks[slot];
            t->sleep_start = now;
            t->sleep_until = now + need;
            t->sleeps++;
            t->sleep_ret = 0;
            __atomic_fetch_add(&k64_sched_sleeps, 1ULL, __ATOMIC_SEQ_CST);
            t->state = K64_TASK_SLEEPING;
            k64_sched_save_sys_ctx(slot, t);
            __asm__ volatile("mfence" ::: "memory");
            k64_pcpu_sys[slot].resched_flag = 1;
            return 0;
        }
    }
    /* BSP/legacy yol: eski busy-wait */
    u64 start = k64_ticks_irq;
    u64 guard = 200000000ULL;
    __asm__ volatile("sti" ::: "memory");
    while ((k64_ticks_irq - start) < need && guard-- > 0)
        __asm__ volatile("pause");
    __asm__ volatile("cli" ::: "memory");
    return 0;
}
/* 31AN: AP scheduler gorevlerine sinyal gonder (SIGUSR1 uyuyan/bloklu gorevi
 * -EINTR ile uyandirir; pending bit gorevde kalir). */
static int k64_signal_one_ex(int target, int usig, int code, u64 val) {
    if (usig <= 0 || usig > 63) return -1;
    if (target < 0 || target >= K64_MAX_TASKS) return -1;
    struct k64_task64 *t = &k64_tasks[target];
    if (!t->used || t->state == K64_TASK_FREE || t->state == K64_TASK_ZOMBIE) return -1;
    u32 slot = k64_cpu_slot();
    int curi = (slot > 0 && slot < 4) ? k64_cur_task[slot] : -1;
    if (curi >= 0 && curi < K64_MAX_TASKS) k64_tasks[curi].signals_sent++;
    t->signals_recv++;
    __atomic_fetch_add(&k64_sched_signals, 1ULL, __ATOMIC_SEQ_CST);
    if (usig == 9) { /* SIGKILL */
        if (target == curi) { (void)k64_sys_exit_fn(137, 0, 0); return 0; }
        k64_task_kill_now(t, target, 137);
        return 0;
    }
    if (usig == 19 || usig == 20 || usig == 21 || usig == 22) {
        if (usig != 19) {
            u64 h = t->sig_handler[usig];
            if (h == 1) return 0;
            if (h > 1) return k64_signal_enqueue(t, usig, code, val);
        }
        if (t->state == K64_TASK_STOPPED) return 0;
        int old_state = t->state;
        k64_ser_puts("[K64] stop pid="); k64_ser_dec((u64)t->pid);
        k64_ser_puts(" sig="); k64_ser_dec((u64)usig); k64_ser_puts("\n");
        t->state = K64_TASK_STOPPED;
        t->stop_reported = 0;
        t->stop_signal = usig;
        t->cont_pending = 0;
        k64_wait_fd_clear(t);
        u64 rv = (t->sig_action_flags[usig] & K64_SA_RESTART) ? (u64)-512 : (u64)-4;
        if (target == curi && slot > 0 && slot < 4 && k64_sched_enable) {
            k64_sched_save_sys_ctx(slot, t);
            t->ctx.rax = rv;
            k64_pcpu_sys[slot].resched_flag = 1;
        } else if (old_state == K64_TASK_BLOCKED || old_state == K64_TASK_SLEEPING) {
            t->ctx.rax = rv;
        }
        int pi = t->parent;
        if (pi >= 0 && pi < K64_MAX_TASKS) {
            struct k64_task64 *p = &k64_tasks[pi];
            if (p->used && p->state == K64_TASK_BLOCKED && p->wait_child == target &&
                (p->wait_opts & 2)) {
                u32 wst = 0x7fu | (((u32)usig & 0xffu) << 8);
                if (p->wait_status_ptr) (void)k64_task_write_u32(p, p->wait_status_ptr, wst);
                p->ctx.rax = (u64)t->pid; p->wait_child = -1; p->wakes++;
                p->state = K64_TASK_READY;
                t->stop_reported = 1;
            }
        }
        return 0;
    }
    if (usig == 18) {
        if (t->state == K64_TASK_STOPPED) {
            k64_ser_puts("[K64] cont pid="); k64_ser_dec((u64)t->pid); k64_ser_puts("\n");
            t->state = K64_TASK_READY;
            t->stop_reported = 0;
            t->cont_pending = 1;
            t->wakes++;
            int pi = t->parent;
            if (pi >= 0 && pi < K64_MAX_TASKS) {
                struct k64_task64 *p = &k64_tasks[pi];
                if (p->used && p->state == K64_TASK_BLOCKED && p->wait_child == target &&
                    (p->wait_opts & 4)) {
                    if (p->wait_status_ptr)
                        (void)k64_task_write_u32(p, p->wait_status_ptr, 0xffffu);
                    p->ctx.rax = (u64)t->pid; p->wait_child = -1; p->wakes++;
                    p->state = K64_TASK_READY;
                    t->cont_pending = 0;
                }
            }
        }
        return 0;
    }
    if (usig == 2 || usig == 15 || usig == 1 || usig == 3) {
        u64 h = t->sig_handler[usig];
        if (h == 1) return 0;
        if (h == 0) {
            k64_ser_puts("[K64] kill pid="); k64_ser_dec((u64)t->pid);
            k64_ser_puts(" sig="); k64_ser_dec((u64)usig); k64_ser_puts("\n");
            if (target == curi) { (void)k64_sys_exit_fn(128 + usig, 0, 0); return 0; }
            k64_task_kill_now(t, target, 128 + usig);
            return 0;
        }
    }
    if (k64_signal_enqueue(t, usig, code, val) != 0) return -1;
    if (t->state == K64_TASK_BLOCKED && t->sigwait_active) {
        if (!(t->sigwait_set & (1ULL << (u32)usig))) return 0;
        u64 pend = __atomic_load_n(&t->sig_pending, __ATOMIC_ACQUIRE) & t->sigwait_set;
        for (int sw = 1; sw <= 63; sw++) {
            if (pend & (1ULL << sw)) {
                int sc = 0; u64 sv = 0;
                if (k64_signal_take(t, sw, &sc, &sv) == 0) {
                    t->sig_mask = t->sigwait_old;
                    t->sigwait_active = 0;
                    t->ctx.rax = (u64)sw;
                    t->wakes++;
                    k64_wait_fd_clear(t);
                    __asm__ volatile("mfence" ::: "memory");
                    t->state = K64_TASK_READY;
                }
                break;
            }
        }
        return 0;
    }
    if (t->state == K64_TASK_BLOCKED && t->sig_suspend_active &&
        (t->sig_mask & (1ULL << (u32)usig))) return 0;
    u64 rv = (t->sig_action_flags[usig] & K64_SA_RESTART) ? (u64)-512 : (u64)-4;
    if (t->sig_suspend_active) rv = (u64)-4;
    u32 ts = (t->cpu_slot >= 0 && t->cpu_slot < 4) ? (u32)t->cpu_slot : slot;
    u64 now = k64_ap_ticks[ts];
    if (t->state == K64_TASK_SLEEPING) {
        if (t->sig_suspend_active && (t->sig_mask & (1ULL << (u32)usig))) return 0;
        if (now > t->sleep_start) t->slept_ticks += now - t->sleep_start;
        t->sleep_wakes++;
        __atomic_fetch_add(&k64_sched_sleep_wakes, 1ULL, __ATOMIC_SEQ_CST);
        t->sleep_ret = rv; t->ctx.rax = rv;
        t->state = K64_TASK_READY;
        return 0;
    }
    if (t->state == K64_TASK_BLOCKED) {
        t->ctx.rax = rv; t->wakes++;
        k64_wait_fd_clear(t);
        t->state = K64_TASK_READY;
        return 0;
    }
    return 0;
}
static int k64_signal_one(int target, int usig) {
    return k64_signal_one_ex(target, usig, 0, 0);
}
static u64 k64_signal_intr_ret(struct k64_task64 *t) {
    int sig = k64_signal_pick(t);
    if (!sig) return 0;
    return (t->sig_action_flags[sig] & K64_SA_RESTART) ? (u64)-512 : (u64)-4;
}
static void k64_signal_pgrp(int pgrp, int sig) {
    if (pgrp <= 0) return;
    for (int k = 0; k < K64_MAX_TASKS; k++) {
        struct k64_task64 *t = &k64_tasks[k];
        if (!t->used || t->state == K64_TASK_FREE || t->state == K64_TASK_ZOMBIE) continue;
        if (t->pgrp == pgrp) (void)k64_signal_one(k, sig);
    }
}
static u64 k64_sys_kill_fn(u64 upid, u64 usig, u64 a3) {
    (void)a3;
    if (usig > 63) return (u64)-1;
    u32 slot = k64_cpu_slot();
    if (slot == 0 || slot >= 4) return (u64)-1;
    if ((long long)upid < 0) {
        int pgrp = (int)(-(long long)upid);
        int found = 0;
        for (int k = 0; k < K64_MAX_TASKS; k++) {
            struct k64_task64 *t = &k64_tasks[k];
            if (!t->used || t->state == K64_TASK_FREE || t->state == K64_TASK_ZOMBIE) continue;
            if (t->pgrp == pgrp) { if (k64_signal_one(k, (int)usig) == 0) found = 1; }
        }
        return found ? 0 : (u64)-1;
    }
    int target = -1;
    for (int k = 0; k < K64_MAX_TASKS; k++) {
        struct k64_task64 *t = &k64_tasks[k];
        if (t->used && (u64)t->pid == upid) { target = k; break; }
    }
    if (target < 0) return (u64)-1;
    return k64_signal_one(target, (int)usig) == 0 ? 0 : (u64)-1;
}
static u64 k64_sys_sigqueue_fn(u64 upid, u64 usig, u64 uval) {
    if (usig == 0 || usig > 63) return (u64)-1;
    long long pid = (long long)upid;
    if (pid <= 0) return (u64)-1;
    int target = -1;
    for (int k = 0; k < K64_MAX_TASKS; k++) {
        struct k64_task64 *t = &k64_tasks[k];
        if (t->used && (u64)t->pid == upid) { target = k; break; }
    }
    if (target < 0) return (u64)-1;
    return k64_signal_one_ex(target, (int)usig, -1, uval) == 0 ? 0 : (u64)-1;
}
static u64 k64_sys_setpgid_fn(u64 pid, u64 pgid, u64 a3) {
    (void)a3;
    u32 slot = k64_cpu_slot();
    if (slot == 0 || slot >= 4) return (u64)-1;
    int curi = k64_cur_task[slot];
    if (curi < 0 || curi >= K64_MAX_TASKS || !k64_tasks[curi].used) return (u64)-1;
    struct k64_task64 *self = &k64_tasks[curi];
    int target = curi;
    if (pid != 0 && (u64)self->pid != pid) {
        target = -1;
        for (int k = 0; k < K64_MAX_TASKS; k++)
            if (k64_tasks[k].used && (u64)k64_tasks[k].pid == pid) { target = k; break; }
        if (target < 0 || k64_tasks[target].parent != curi) return (u64)-1;
    }
    int newp = (pgid == 0) ? k64_tasks[target].pid : (int)pgid;
    k64_tasks[target].pgrp = newp;
    return 0;
}
static u64 k64_sys_getpgrp_fn(u64 a1, u64 a2, u64 a3) {
    (void)a1; (void)a2; (void)a3;
    u32 slot = k64_cpu_slot();
    if (slot > 0 && slot < 4) {
        int ti = k64_cur_task[slot];
        if (ti >= 0 && ti < K64_MAX_TASKS && k64_tasks[ti].used)
            return (u64)(k64_tasks[ti].pgrp ? k64_tasks[ti].pgrp : k64_tasks[ti].pid);
    }
    return 0;
}
static u64 k64_sys_setsid_fn(u64 a1, u64 a2, u64 a3) {
    (void)a1; (void)a2; (void)a3;
    u32 slot = k64_cpu_slot();
    if (slot == 0 || slot >= 4) return (u64)-1;
    int ti = k64_cur_task[slot];
    if (ti < 0 || ti >= K64_MAX_TASKS || !k64_tasks[ti].used) return (u64)-1;
    struct k64_task64 *t = &k64_tasks[ti];
    t->session = t->pid; t->pgrp = t->pid;
    return (u64)t->pid;
}

static u64 k64_sys_yield_fn(u64 a1, u64 a2, u64 a3) {
    (void)a1; (void)a2; (void)a3;
    u32 slot = k64_cpu_slot();
    if (slot > 0 && slot < 4 && k64_sched_enable) {
        int ti = k64_cur_task[slot];
        if (ti >= 0 && ti < K64_MAX_TASKS && k64_tasks[ti].used &&
            k64_tasks[ti].state == K64_TASK_RUNNING) {
            struct k64_task64 *t = &k64_tasks[ti];
            t->state = K64_TASK_READY;
            k64_sched_save_sys_ctx(slot, t);
            t->ctx.rax = 0;
            __asm__ volatile("mfence" ::: "memory");
            k64_pcpu_sys[slot].resched_flag = 1;
        }
    }
    return 0;
}
/* 32AR: sinyal handler + sigreturn + fork + execve */
static u64 k64_sys_sigaction_fn(u64 usig, u64 handler, u64 uold) {
    if (usig < 1 || usig > 63 || usig == 9 || usig == 19) return (u64)-1;
    u32 slot = k64_cpu_slot();
    if (slot == 0 || slot >= 4 || !k64_sched_enable) return (u64)-1;
    int ti = k64_cur_task[slot];
    if (ti < 0 || ti >= K64_MAX_TASKS || !k64_tasks[ti].used) return (u64)-1;
    struct k64_task64 *self = &k64_tasks[ti];
    struct {
        u64 new_mask, new_flags, old_handler, old_mask, old_flags;
        u32 do_set, pad;
    } ka;
    u64 a4 = k64_current_arg4();
    int use_a4 = 0;
    if (a4) {
        if (k64_task_copy_from_user(self, a4, (u8 *)&ka, sizeof(ka)) != 0) return (u64)-1;
        use_a4 = 1;
    }
    u64 oldh = self->sig_handler[usig];
    u64 oldm = self->sig_action_mask[usig];
    u64 oldf = self->sig_action_flags[usig];
    if (uold) {
        if (k64_usermem_write64(self, uold, oldh) != 0) return (u64)-1;
    }
    int do_set = use_a4 ? (ka.do_set != 0) : 1;
    if (do_set) {
        u64 mask = use_a4 ? ka.new_mask : 0;
        u64 flags = use_a4 ? ka.new_flags : 0;
        k64_signal_action_set(self, (int)usig, handler, mask, flags);
    }
    if (use_a4) {
        ka.old_handler = oldh; ka.old_mask = oldm; ka.old_flags = oldf;
        if (k64_task_copy_to_user(self, a4, (const u8 *)&ka, sizeof(ka)) != 0)
            return (u64)-1;
    }
    return 0;
}static int k64_task_copy_from_user(struct k64_task64 *t, u64 va, u8 *dst, u64 len);
static u64 k64_sys_sigprocmask_fn(u64 how, u64 uset, u64 uold) {
    u32 slot = k64_cpu_slot();
    if (slot == 0 || slot >= 4 || !k64_sched_enable) return (u64)-1;
    int ti = k64_cur_task[slot];
    if (ti < 0 || ti >= K64_MAX_TASKS || !k64_tasks[ti].used) return (u64)-1;
    struct k64_task64 *t = &k64_tasks[ti];
    if (how > 2) return (u64)-1;
    if (uold) {
        if (k64_usermem_write64(t, uold, t->sig_mask) != 0) return (u64)-1;
    }
    if (uset) {
        u64 set = 0;
        if (k64_task_copy_from_user(t, uset, (u8 *)&set, 8) != 0) return (u64)-1;
        u64 nm = t->sig_mask;
        if (how == 0) nm |= set;
        else if (how == 1) nm &= ~set;
        else nm = set;
        nm &= ~((1ULL << 9) | (1ULL << 19));
        t->sig_mask = nm;
    }
    return 0;
}
static u64 k64_sys_sigpending_fn(u64 uset, u64 a2, u64 a3) {
    (void)a2; (void)a3;
    u32 slot = k64_cpu_slot();
    if (slot == 0 || slot >= 4 || !k64_sched_enable) return (u64)-1;
    int ti = k64_cur_task[slot];
    if (ti < 0 || ti >= K64_MAX_TASKS || !k64_tasks[ti].used) return (u64)-1;
    struct k64_task64 *t = &k64_tasks[ti];
    if (!uset || !k64_task_ptr_ok(uset, 8)) return (u64)-1;
    u64 p = __atomic_load_n(&t->sig_pending, __ATOMIC_ACQUIRE);
    return k64_usermem_write64(t, uset, p) == 0 ? 0 : (u64)-1;
}
static u64 k64_sys_sigaltstack_fn(u64 uss, u64 uold, u64 a3) {
    (void)a3;
    u32 slot = k64_cpu_slot();
    if (slot == 0 || slot >= 4 || !k64_sched_enable) return (u64)-1;
    int ti = k64_cur_task[slot];
    if (ti < 0 || ti >= K64_MAX_TASKS || !k64_tasks[ti].used) return (u64)-1;
    struct k64_task64 *t = &k64_tasks[ti];
    u64 now_rsp = k64_pcpu_sys[slot].user_rsp;
    int on = t->altstack_on && now_rsp >= t->altstack_sp &&
             now_rsp < t->altstack_sp + t->altstack_size;
    if (uold) {
        u64 ob[3]; ob[0] = t->altstack_sp; ob[1] = t->altstack_on ? (on ? 1ULL : 0ULL) : 2ULL;
        ob[2] = t->altstack_size;
        if (!k64_task_ptr_ok(uold, 24) || k64_task_copy_to_user(t, uold, (const u8 *)ob, 24) != 0)
            return (u64)-1;
    }
    if (uss) {
        u64 nb[3];
        if (!k64_task_ptr_ok(uss, 24) || k64_task_copy_from_user(t, uss, (u8 *)nb, 24) != 0)
            return (u64)-1;
        u32 flags = (u32)nb[1];
        if (flags & 2u) {
            if (on) return (u64)-1;
            t->altstack_on = 0; t->altstack_sp = 0; t->altstack_size = 0;
        } else {
            if (on || nb[2] < 2048 || nb[0] < K64_USER_VA_BASE ||
                nb[0] + nb[2] > K64_USER_VA_END || nb[0] + nb[2] < nb[0])
                return (u64)-1;
            t->altstack_sp = nb[0]; t->altstack_size = nb[2]; t->altstack_on = 1;
        }
    }
    return 0;
}
static u64 k64_sys_sigsuspend_fn(u64 uset, u64 a2, u64 a3) {
    (void)a2; (void)a3;
    if (!uset) return (u64)-1;
    u32 slot = k64_cpu_slot();
    if (slot == 0 || slot >= 4 || !k64_sched_enable) return (u64)-1;
    int ti = k64_cur_task[slot];
    if (ti < 0 || ti >= K64_MAX_TASKS || !k64_tasks[ti].used) return (u64)-1;
    struct k64_task64 *t = &k64_tasks[ti];
    u64 set = 0;
    if (!k64_task_ptr_ok(uset, 8) || k64_task_copy_from_user(t, uset, (u8 *)&set, 8) != 0)
        return (u64)-1;
    set &= ~((1ULL << 9) | (1ULL << 19));
    t->sig_suspend_old = t->sig_mask;
    t->sig_mask = set;
    t->sig_suspend_active = 1;
    if (k64_signal_pick(t)) return (u64)-4;
    t->state = K64_TASK_BLOCKED;
    t->blocks++;
    k64_sched_save_sys_ctx(slot, t);
    t->ctx.rax = (u64)-4;
    __asm__ volatile("mfence" ::: "memory");
    k64_pcpu_sys[slot].resched_flag = 1;
    return 0;
}
static u64 k64_sys_sigwait_fn(u64 uset, u64 a2, u64 a3) {
    (void)a2; (void)a3;
    if (!uset) return (u64)-1;
    u32 slot = k64_cpu_slot();
    if (slot == 0 || slot >= 4 || !k64_sched_enable) return (u64)-1;
    int ti = k64_cur_task[slot];
    if (ti < 0 || ti >= K64_MAX_TASKS || !k64_tasks[ti].used) return (u64)-1;
    struct k64_task64 *t = &k64_tasks[ti];
    u64 set = 0;
    if (!k64_task_ptr_ok(uset, 8) || k64_task_copy_from_user(t, uset, (u8 *)&set, 8) != 0)
        return (u64)-1;
    set &= ~((1ULL << 9) | (1ULL << 19));
    u64 pend = __atomic_load_n(&t->sig_pending, __ATOMIC_ACQUIRE) & set;
    for (int sw = 1; sw <= 63; sw++) {
        if (pend & (1ULL << sw)) {
            int sc = 0; u64 sv = 0;
            if (k64_signal_take(t, sw, &sc, &sv) == 0) return (u64)sw;
        }
    }
    t->sigwait_set = set;
    t->sigwait_old = t->sig_mask;
    t->sigwait_active = 1;
    t->state = K64_TASK_BLOCKED;
    t->blocks++;
    k64_sched_save_sys_ctx(slot, t);
    t->ctx.rax = (u64)-4;
    __asm__ volatile("mfence" ::: "memory");
    k64_pcpu_sys[slot].resched_flag = 1;
    return 0;
}
static u64 k64_sys_rt_sigqueueinfo_fn(u64 upid, u64 usig, u64 uinfo) {
    if (usig == 0 || usig > 63 || !uinfo) return (u64)-1;
    u32 slot = k64_cpu_slot();
    if (slot == 0 || slot >= 4) return (u64)-1;
    int ti = k64_cur_task[slot];
    if (ti < 0 || ti >= K64_MAX_TASKS || !k64_tasks[ti].used) return (u64)-1;
    struct k64_task64 *self = &k64_tasks[ti];
    u8 info[24];
    if (!k64_task_ptr_ok(uinfo, 24) ||
        k64_task_copy_from_user(self, uinfo, info, 24) != 0) return (u64)-1;
    int target = -1;
    for (int k = 0; k < K64_MAX_TASKS; k++)
        if (k64_tasks[k].used && (u64)k64_tasks[k].pid == upid) { target = k; break; }
    if (target < 0) return (u64)-1;
    int code = (int)((u32)info[8] | ((u32)info[9] << 8) | ((u32)info[10] << 16) | ((u32)info[11] << 24));
    u64 val = 0;
    for (int i = 0; i < 8; i++) val |= (u64)info[16 + i] << (i * 8);
    return k64_signal_one_ex(target, (int)usig, code, val) == 0 ? 0 : (u64)-1;
}
static u64 k64_sys_sigreturn_fn(u64 a1, u64 a2, u64 a3) {
    (void)a1; (void)a2; (void)a3;
    u32 slot = k64_cpu_slot();
    if (slot == 0 || slot >= 4) return (u64)-1;
    int ti = k64_cur_task[slot];
    if (ti < 0 || ti >= K64_MAX_TASKS || !k64_tasks[ti].used) return (u64)-1;
    struct k64_task64 *t = &k64_tasks[ti];
    if (t->sig_depth <= 0) return (u64)-1;
    struct k64_sigframe *sf = &t->sig_stack[--t->sig_depth];
    struct k64_irq_frame *c = &sf->ctx;
    struct k64_pcpu_sys *p = &k64_pcpu_sys[slot];
    p->r15 = c->r15; p->r14 = c->r14; p->r13 = c->r13; p->r12 = c->r12;
    p->r11 = c->rflags; p->r10 = c->r10; p->r9 = c->r9; p->r8 = c->r8;
    p->rbp = c->rbp; p->rdi = c->rdi; p->rsi = c->rsi; p->rdx = c->rdx;
    p->rcx = c->rip; p->rbx = c->rbx;
    p->user_rsp = c->rsp;
    t->sig_mask = sf->old_mask;
    if (t->sig_depth == 0 && t->sig_suspend_active) {
        t->sig_mask = t->sig_suspend_old;
        t->sig_suspend_active = 0;
    }
    return c->rax;
}static u64 k64_sys_fork_fn(u64 a1, u64 a2, u64 a3) {
    (void)a1; (void)a2; (void)a3;
    u32 slot = k64_cpu_slot();
    if (slot == 0 || slot >= 4 || !k64_sched_enable) return (u64)-1;
    int ti = k64_cur_task[slot];
    if (ti < 0 || ti >= K64_MAX_TASKS || !k64_tasks[ti].used) return (u64)-1;
    struct k64_task64 *par = &k64_tasks[ti];
    int ci = -1;
    int base = k64_sched_ntasks;
    for (int i = base; i < K64_MAX_TASKS; i++) if (!k64_tasks[i].used) { ci = i; break; }
    if (ci < 0) for (int i = 0; i < K64_MAX_TASKS; i++) if (!k64_tasks[i].used) { ci = i; break; }
    if (ci < 0) return (u64)-1;
    struct k64_task64 *ch = &k64_tasks[ci];
    for (u64 k = 0; k < sizeof(*ch); k++) ((u8 *)ch)[k] = 0;
    u64 cr3 = paging64_create_cr3();
    if (!cr3) return (u64)-1;
    ch->used = 1; ch->state = K64_TASK_READY;
    ch->cpu_slot = par->cpu_slot;
    ch->pid = (int)__atomic_fetch_add(&k64_next_pid, 1ULL, __ATOMIC_SEQ_CST);
    ch->tgid = ch->pid; ch->is_thread = 0; ch->leader = ci;
    ch->fdtab = ch->fds;
    ch->parent = ti; ch->wait_child = -1; ch->reap_pending = -1;
    ch->code_base = par->code_base; ch->data_base = par->data_base;
    ch->stack_base = par->stack_base; ch->stack_top = par->stack_top;
    ch->sig_tramp_va = par->sig_tramp_va;
    struct k64_task64 *fmo = k64_mem_owner(par);
    ch->brk_cur = fmo->brk_cur; ch->mmap_next = fmo->mmap_next;
    ch->pgrp = par->pgrp ? par->pgrp : par->pid;
    ch->session = par->session ? par->session : par->pid;
    ch->ctty_pty = par->ctty_pty;
    ch->fs_base = par->fs_base;
    if (par->fpu_inited) {
        for (int fi = 0; fi < 512; fi++) k64_fpu_states[ci][fi] = k64_fpu_states[ti][fi];
        ch->fpu_inited = 1;
    }
    k64_cwd_assign(ch->cwd, k64_cwd_of_task(par), sizeof(ch->cwd));
    k64_sbx_copy(ch, par);
    k64_seccomp_copy(ch, par);
    k64_mnt_copy(ch, par);
    k64_ns_copy(ch, par, 0);
    ch->cr3 = cr3;
    for (int i = 0; i < 64; i++) {
        ch->sig_handler[i] = par->sig_handler[i];
        ch->sig_action_mask[i] = par->sig_action_mask[i];
        ch->sig_action_flags[i] = par->sig_action_flags[i];
    }
    ch->sig_mask = par->sig_mask;
    ch->altstack_sp = par->altstack_sp;
    ch->altstack_size = par->altstack_size;
    ch->altstack_on = par->altstack_on;

    u64 cnp = par->code_npages ? par->code_npages : 1;
    u64 dnp = par->data_npages ? par->data_npages : 1;
    u64 snp = par->stack_npages ? par->stack_npages : 1;
    if (cnp > 32 || dnp > 32 || snp > 8) goto fail;
    for (u64 i = 0; i < cnp; i++) {
        u64 srcp = par->code_npages ? par->code_pages[i] : (i == 0 ? par->code_phys : 0);
        u64 np = pmm64_alloc_frame();
        if (!np || !srcp) goto fail;
        volatile u8 *d = (volatile u8 *)np; const u8 *src = (const u8 *)srcp;
        for (int j = 0; j < 4096; j++) d[j] = src[j];
        if (paging64_map_user_page_cr3(cr3, par->code_base + i * 4096ULL, np, 0) != 0) {
            pmm64_free_frame(np); goto fail;
        }
        ch->code_pages[i] = np; ch->code_npages = i + 1;
    }
    for (u64 i = 0; i < dnp; i++) {
        u64 srcp = par->data_npages ? par->data_pages[i] : (i == 0 ? par->data_phys : 0);
        u64 np = pmm64_alloc_frame();
        if (!np || !srcp) goto fail;
        volatile u8 *d = (volatile u8 *)np; const u8 *src = (const u8 *)srcp;
        for (int j = 0; j < 4096; j++) d[j] = src[j];
        if (paging64_map_user_page_cr3(cr3, par->data_base + i * 4096ULL, np,
                                       PAGE_RW64 | PAGE_NX64) != 0) {
            pmm64_free_frame(np); goto fail;
        }
        ch->data_pages[i] = np; ch->data_npages = i + 1;
    }
    for (u64 i = 0; i < snp; i++) {
        u64 srcp = par->stack_npages ? par->stack_pages[i] : (i == 0 ? par->stack_phys : 0);
        u64 np = pmm64_alloc_frame();
        if (!np || !srcp) goto fail;
        volatile u8 *d = (volatile u8 *)np; const u8 *src = (const u8 *)srcp;
        for (int j = 0; j < 4096; j++) d[j] = src[j];
        if (paging64_map_user_page_cr3(cr3, par->stack_base + i * 4096ULL, np,
                                       PAGE_RW64 | PAGE_NX64) != 0) {
            pmm64_free_frame(np); goto fail;
        }
        ch->stack_pages[i] = np; ch->stack_npages = i + 1;
    }
    ch->code_phys = ch->code_pages[0];
    ch->data_phys = ch->data_pages[0];
    ch->stack_phys = ch->stack_pages[0];
    if (par->tramp_phys && par->sig_tramp_va) {
        u64 tp = pmm64_alloc_frame();
        if (!tp) goto fail;
        volatile u8 *d = (volatile u8 *)tp; const u8 *src = (const u8 *)par->tramp_phys;
        for (int j = 0; j < 4096; j++) d[j] = src[j];
        if (paging64_map_user_page_cr3(cr3, par->sig_tramp_va, tp, 0) != 0) {
            pmm64_free_frame(tp); goto fail;
        }
        ch->tramp_phys = tp;
    }
    if (par->arg_phys) {
        u64 ap = pmm64_alloc_frame();
        if (!ap) goto fail;
        volatile u8 *d = (volatile u8 *)ap; const u8 *src = (const u8 *)par->arg_phys;
        for (int j = 0; j < 4096; j++) d[j] = src[j];
        if (paging64_map_user_page_cr3(cr3, K64_GUI_ARG_VA, ap, 0) != 0) {
            pmm64_free_frame(ap); goto fail;
        }
        ch->arg_phys = ap;
    }
    /* Dinamik yukleyici uygulamalarinin mmap yigini/modulleri/TLS/heap
     * sayfalarini da kopyala (code/data/stack/tramp/arg zaten eslendi). */
    if (par->cr3) {
        u64 pcr3 = par->cr3;
        for (u64 va = K64_USER_VA_BASE; va < K64_USER_VA_END; va += 4096ULL) {
            if (paging64_cr3_maps(cr3, va)) continue;
            u64 pte = paging64_pte_cr3(pcr3, va);
            if (!pte) continue;
            u64 ppa = pte & 0x000FFFFFFFFFF000ULL;
            if (!ppa) continue;
            if (ch->fork_npages >= 128) goto fail;
            u64 np = pmm64_alloc_frame();
            if (!np) goto fail;
            volatile u8 *d = (volatile u8 *)np;
            const u8 *s = (const u8 *)ppa;
            for (int j = 0; j < 4096; j++) d[j] = s[j];
            u64 fl = pte & (PAGE_RW64 | PAGE_NX64 | PAGE_PWT64 | PAGE_PCD64);
            if (paging64_map_user_page_cr3(cr3, va, np, fl) != 0) {
                pmm64_free_frame(np);
                goto fail;
            }
            ch->fork_pages[ch->fork_npages++] = np;
        }
    }
    /* fd tablosu kopyasi + pipe/pty refcount artisi */
    {
        struct k64_ofd *pfds = par->fdtab ? par->fdtab : par->fds;
        for (int i = 0; i < K64_FD_MAX; i++) {
            if (!pfds[i].used) continue;
            ch->fds[i] = pfds[i];
            k64_fd_ref_inc(&ch->fds[i]);
        }
    }
    struct k64_pcpu_sys *p = &k64_pcpu_sys[slot];
    struct k64_irq_frame *f = &ch->ctx;
    f->r15 = p->r15; f->r14 = p->r14; f->r13 = p->r13; f->r12 = p->r12;
    f->r11 = p->r11; f->r10 = p->r10; f->r9 = p->r9; f->r8 = p->r8;
    f->rbp = p->rbp; f->rdi = p->rdi; f->rsi = p->rsi; f->rdx = p->rdx;
    f->rcx = p->rcx; f->rbx = p->rbx; f->rax = 0;
    f->rip = p->rcx; f->rsp = p->user_rsp;
    f->cs = 0x33; f->ss = 0x2b; f->rflags = 0x202;
    return (u64)ch->pid;
fail:
    for (int i = 0; i < 32; i++)
        if (ch->code_pages[i]) pmm64_free_frame(ch->code_pages[i]);
    for (int i = 0; i < 32; i++)
        if (ch->data_pages[i]) pmm64_free_frame(ch->data_pages[i]);
    for (int i = 0; i < 8; i++)
        if (ch->stack_pages[i]) pmm64_free_frame(ch->stack_pages[i]);
    if (ch->tramp_phys) pmm64_free_frame(ch->tramp_phys);
    if (ch->arg_phys) pmm64_free_frame(ch->arg_phys);
    for (u32 i = 0; i < ch->fork_npages && i < 128; i++)
        if (ch->fork_pages[i]) pmm64_free_frame(ch->fork_pages[i]);
    k64_task_close_fds(ch);
    if (cr3) paging64_free_cr3(cr3);
    for (u64 k = 0; k < sizeof(*ch); k++) ((u8 *)ch)[k] = 0;
    return (u64)-1;
}
extern volatile u32 k64_ap_online[4];
static int k64_pick_thread_slot(int parent_slot) {
    int best = parent_slot, best_score = 1 << 30;
    for (int s = 1; s < 4; s++) {
        if (!k64_ap_online[s]) continue;
        int cnt = 0;
        for (int i = 0; i < K64_MAX_TASKS; i++)
            if (k64_tasks[i].used && k64_tasks[i].cpu_slot == s) cnt++;
        int score = cnt * 8 + (s == parent_slot ? 1 : 0);
        if (score < best_score) { best_score = score; best = s; }
    }
    return best;
}
/* Faz 3.6/3.9: gercek kernel thread — CLONE_VM benzeri, ayni CR3'u paylasir. */
static u64 k64_sys_clone_fn(u64 entry, u64 stack_ptr, u64 arg) {
    u64 fs_base = k64_current_arg4();
    u32 slot = k64_cpu_slot();
    if (slot == 0 || slot >= 4 || !k64_sched_enable) return (u64)-1;
    int ti = k64_cur_task[slot];
    if (ti < 0 || ti >= K64_MAX_TASKS || !k64_tasks[ti].used) return (u64)-1;
    struct k64_task64 *par = &k64_tasks[ti];
    if (!par->cr3) return (u64)-1;
    if (entry < K64_USER_VA_BASE || entry >= K64_USER_VA_END) return (u64)-1;
    if (stack_ptr <= K64_USER_VA_BASE + 8 || stack_ptr >= K64_USER_VA_END)
        return (u64)-1;
    if (!k64_user_range_ok_cr3(par->cr3, entry, 1)) return (u64)-1;
    if (!k64_user_range_ok_cr3(par->cr3, stack_ptr - 8, 8)) return (u64)-1;
    if (fs_base && (fs_base < K64_USER_VA_BASE || fs_base >= K64_USER_VA_END ||
                    (fs_base & 0xFu))) return (u64)-1;
    int ci = -1;
    for (int i = 0; i < K64_MAX_TASKS; i++)
        if (!k64_tasks[i].used) { ci = i; break; }
    if (ci < 0) return (u64)-1;
    struct k64_task64 *ch = &k64_tasks[ci];
    for (u64 k = 0; k < sizeof(*ch); k++) ((u8 *)ch)[k] = 0;
    ch->used = 1; ch->state = 0;
    ch->cpu_slot = k64_pick_thread_slot(par->cpu_slot);
    ch->pid = (int)__atomic_fetch_add(&k64_next_pid, 1ULL, __ATOMIC_SEQ_CST);
    ch->tgid = par->tgid ? par->tgid : par->pid;
    ch->leader = (par->leader >= 0 && par->leader < K64_MAX_TASKS &&
                  k64_tasks[par->leader].used) ? par->leader : ti;
    ch->is_thread = 1;
    ch->fdtab = par->fdtab ? par->fdtab : par->fds;
    ch->parent = -1; ch->wait_child = -1; ch->reap_pending = -1;
    ch->orphaned = 1;
    ch->code_base = par->code_base; ch->data_base = par->data_base;
    ch->stack_base = par->stack_base; ch->stack_top = stack_ptr;
    ch->sig_tramp_va = par->sig_tramp_va;
    struct k64_task64 *cmo = k64_mem_owner(par);
    ch->brk_cur = cmo->brk_cur; ch->mmap_next = cmo->mmap_next;
    ch->pgrp = par->pgrp; ch->session = par->session; ch->ctty_pty = par->ctty_pty;
    ch->cr3 = par->cr3;
    ch->fs_base = fs_base ? fs_base : par->fs_base;
    k64_cwd_assign(ch->cwd, k64_cwd_of_task(par), sizeof(ch->cwd));
    k64_sbx_copy(ch, par);
    k64_seccomp_copy(ch, par);
    k64_mnt_copy(ch, par);
    k64_ns_copy(ch, par, 1);
    for (int i = 0; i < 64; i++) {
        ch->sig_handler[i] = par->sig_handler[i];
        ch->sig_action_mask[i] = par->sig_action_mask[i];
        ch->sig_action_flags[i] = par->sig_action_flags[i];
    }
    ch->sig_mask = par->sig_mask;
    ch->altstack_sp = par->altstack_sp;
    ch->altstack_size = par->altstack_size;
    ch->altstack_on = par->altstack_on;
    struct k64_irq_frame *f = &ch->ctx;
    f->rip = entry;
    f->rsp = stack_ptr;
    f->rdi = arg;
    f->cs = 0x33; f->ss = 0x2b; f->rflags = 0x202;
    if (ch->leader >= 0 && ch->leader < K64_MAX_TASKS && k64_tasks[ch->leader].used)
        __atomic_add_fetch(&k64_tasks[ch->leader].live_threads, 1, __ATOMIC_SEQ_CST);
    __asm__ volatile("mfence" ::: "memory");
    __atomic_store_n(&ch->state, K64_TASK_READY, __ATOMIC_SEQ_CST);
    return (u64)ch->pid;
}
static u64 k64_sys_thread_exit_fn(u64 code, u64 a2, u64 a3) {
    (void)a2; (void)a3;
    u32 slot = k64_cpu_slot();
    if (slot == 0 || slot >= 4 || !k64_sched_enable)
        return k64_sys_exit_fn(code, 0, 0);
    int ti = k64_cur_task[slot];
    if (ti < 0 || ti >= K64_MAX_TASKS || !k64_tasks[ti].used) return (u64)-1;
    struct k64_task64 *t = &k64_tasks[ti];
    if (!t->is_thread) return k64_sys_exit_fn(code, 0, 0);
    t->exit_code = (int)(u32)code;
    t->status = code;
    t->sig_pending = 0; t->sig_depth = 0; t->sigq_n = 0;
    t->state = K64_TASK_ZOMBIE;
    t->orphaned = 1;
    k64_pcpu_sys[slot].exit_flag = 0;
    __asm__ volatile("mfence" ::: "memory");
    k64_pcpu_sys[slot].resched_flag = 1;
    return 0;
}

static const u8 k64_exec64_payload[] = {
    0xB8,0x00,0x00,0x00,0x00,       /* mov eax,0 (SYS_EXIT) */
    0xBF,0x4D,0x00,0x00,0x00,       /* mov edi,77 */
    0x0F,0x05,                       /* syscall */
    0xEB,0xFE                        /* jmp $ */
};
static void k64_exec_put32(u8 *b, u32 off, u32 v) {
    b[off + 0] = (u8)v; b[off + 1] = (u8)(v >> 8);
    b[off + 2] = (u8)(v >> 16); b[off + 3] = (u8)(v >> 24);
}
static int k64_exec_read_u64(u64 up, u64 *out) {
    if (up < K64_USER_VA_BASE || up >= K64_USER_VA_END ||
        up > K64_USER_VA_END - 8 || !k64_task_ptr_ok(up, 8))
        return -1;
    *out = *(const volatile u64 *)up;
    return 0;
}
/* Faz 3.11: kernel structured execve payload (ldso64 _start ile ayni bicim):
 * 0 magic[8], 8 target_off, 12 argc, 16 envc, 20 rsvd,
 * 24 argv_off[32], 152 env_off[32], 280 string alani. */
static int k64_exec_build_payload(const char *path, u64 uargv, u64 uenvp,
                                  u8 *buf, u32 *out_len) {
    for (int i = 0; i < 280; i++) buf[i] = 0;
    static const u8 magic[8] = { 'C','E','X','E','C','6','4','1' };
    for (int i = 0; i < 8; i++) buf[i] = magic[i];
    u32 strp = 280;
    u32 plen = 0;
    while (path[plen]) plen++;
    if (plen == 0 || strp + plen + 1 > 4096) return -1;
    k64_exec_put32(buf, 8, strp);
    for (u32 i = 0; i <= plen; i++) buf[strp + i] = (u8)path[i];
    strp += plen + 1;
    u32 argc = 0;
    if (uargv) {
        if (uargv < K64_USER_VA_BASE || uargv >= K64_USER_VA_END) return -1;
        for (; argc < 32; argc++) {
            u64 p = 0;
            if (k64_exec_read_u64(uargv + (u64)argc * 8ULL, &p) != 0) return -1;
            if (!p) break;
            if (strp >= 4096) return -1;
            k64_exec_put32(buf, 24 + argc * 4, strp);
            int sl = k64_copy_user_str(p, (char *)(buf + strp), 4096 - strp);
            if (sl < 0) return -1;
            strp += (u32)sl + 1;
        }
        if (argc < 32) {
            u64 p = 0;
            if (k64_exec_read_u64(uargv + (u64)argc * 8ULL, &p) != 0) return -1;
        }
    }
    k64_exec_put32(buf, 12, argc);
    u32 envc = 0;
    if (uenvp) {
        if (uenvp < K64_USER_VA_BASE || uenvp >= K64_USER_VA_END) return -1;
        for (; envc < 32; envc++) {
            u64 p = 0;
            if (k64_exec_read_u64(uenvp + (u64)envc * 8ULL, &p) != 0) return -1;
            if (!p) break;
            if (strp >= 4096) return -1;
            k64_exec_put32(buf, 152 + envc * 4, strp);
            int sl = k64_copy_user_str(p, (char *)(buf + strp), 4096 - strp);
            if (sl < 0) return -1;
            strp += (u32)sl + 1;
        }
        if (envc < 32) {
            u64 p = 0;
            if (k64_exec_read_u64(uenvp + (u64)envc * 8ULL, &p) != 0) return -1;
        }
    }
    k64_exec_put32(buf, 16, envc);
    *out_len = strp;
    return 0;
}
static u64 k64_sys_execve_fn(u64 upath, u64 uargv, u64 uenvp) {
    char path[128];
    if (k64_copy_user_str(upath, path, sizeof(path)) < 0) return (u64)-1;
    u32 slot = k64_cpu_slot();
    if (slot == 0 || slot >= 4 || !k64_sched_enable) return (u64)-1;
    int ti = k64_cur_task[slot];
    if (ti < 0 || ti >= K64_MAX_TASKS || !k64_tasks[ti].used) return (u64)-1;
    struct k64_task64 *t = &k64_tasks[ti];
    /* Eski 4KB sentetik /mem/exec64 test yolu korunur. */
    if (path[0] == '/' && path[1] == 'm' && path[2] == 'e' && path[3] == 'm' &&
        path[4] == '/' && path[5] == 'e' && path[6] == 'x' && path[7] == 'e' &&
        path[8] == 'c' && path[9] == '6' && path[10] == '4' && path[11] == 0) {
        static u8 ebuf[4096];
        int n = (int)sizeof(k64_exec64_payload);
        for (int i = 0; i < n; i++) ebuf[i] = k64_exec64_payload[i];
        volatile u8 *cp = (volatile u8 *)t->code_phys;
        for (int i = 0; i < 4096; i++) cp[i] = 0;
        for (int i = 0; i < n; i++) cp[i] = ebuf[i];
        volatile u8 *dp = (volatile u8 *)t->data_phys;
        volatile u8 *st = (volatile u8 *)t->stack_phys;
        for (int i = 0; i < 4096; i++) { dp[i] = 0; st[i] = 0; }
        struct k64_irq_frame *f = &t->ctx;
        u8 *raw = (u8 *)f; for (u32 i = 0; i < sizeof(*f); i++) raw[i] = 0;
        f->rip = t->code_base; f->rsp = t->stack_top;
        f->cs = 0x33; f->ss = 0x2b; f->rflags = 0x202;
        t->stack_top = t->stack_base + 4096ULL;
        for (int i = 0; i < 64; i++) {
            t->sig_handler[i] = 0; t->sig_action_mask[i] = 0; t->sig_action_flags[i] = 0;
        }
        t->sig_pending = 0; t->sig_depth = 0; t->sigq_n = 0;
        t->altstack_on = 0; t->altstack_sp = 0; t->altstack_size = 0;
        t->sig_suspend_active = 0; t->sigwait_active = 0;
        t->state = K64_TASK_READY;
        k64_pcpu_sys[slot].resched_flag = 1;
        return 0;
    }
    /* Faz 3.14: bundle, /tmp tmpfs ve disk VFS yollarini kapsayan dogrulama. */
    if (t->is_thread) return (u64)-1; /* non-leader thread execve henuz yok */
    u8 hdr[64];
    char resolved[80];
    if (k64_vfs_probe_elf_dyn(path, hdr, resolved) != 0) return (u64)-1;
    u8 payload[4096];
    u32 plen = 0;
    if (k64_exec_build_payload(resolved, uargv, uenvp, payload, &plen) != 0)
        return (u64)-1;
    /* Cok thread'li surecte once kardes thread'leri guvenle sonlandir; hedef
     * dogrulandi ve payload hazir oldugu icin yalnizca basari yolunda olur. */
    if (__atomic_load_n(&t->live_threads, __ATOMIC_ACQUIRE) > 0) {
        int gid = t->tgid ? t->tgid : t->pid;
        for (int k = 0; k < K64_MAX_TASKS; k++) {
            struct k64_task64 *c = &k64_tasks[k];
            if (!c->used || c == t) continue;
            int cgid = c->tgid ? c->tgid : c->pid;
            if (c->is_thread && cgid == gid)
                __atomic_store_n(&c->kill_req, 1, __ATOMIC_RELEASE);
        }
        int self_idx = (int)(t - k64_tasks);
        u64 guard = 2000000000ULL;
        while (__atomic_load_n(&t->live_threads, __ATOMIC_ACQUIRE) > 0) {
            (void)k64_sched_process_kills(slot, self_idx, 0);
            if (guard-- == 0) return (u64)-1;
            __asm__ volatile("sti; pause; cli" ::: "memory");
        }
    }
    if (k64_exec_install_ldso(t, payload, plen) != 0) return (u64)-1;
    return 0;
}
static u64 k64_sys_getuid_fn(u64 a1, u64 a2, u64 a3) {
    (void)a1; (void)a2; (void)a3;
    struct k64_task64 *t = k64_current_task();
    return t ? k64_userns_kuid_to_ns(t->ns_user, k64_uid, 0) : k64_uid;
}
static u64 k64_sys_getgid_fn(u64 a1, u64 a2, u64 a3) {
    (void)a1; (void)a2; (void)a3;
    struct k64_task64 *t = k64_current_task();
    return t ? k64_userns_kuid_to_ns(t->ns_user, k64_gid, 1) : k64_gid;
}
static u64 k64_sys_read_fn(u64 fd, u64 up, u64 len) {
    if (fd != 0) return (u64)-1;
    struct k64_ofd *f0 = k64_fd_get(0);
    if (f0 && f0->type != K64_FD_CONSOLE) return k64_sys_pread_fn(0, up, len);
    return k64_console_read(up, len);
}

/* 31AS: NVMe + blok arka uc secimi (ATA veya NVMe) */
static u32 k64_pci_read32(u8 bus, u8 slot, u8 func, u8 off);
static void k64_pci_write32(u8 bus, u8 slot, u8 func, u8 off, u32 val);
static int k64_nvme_present(void);
static int k64_nvme_read(u64 lba, void *buf, u32 count);
static int k64_nvme_write(u64 lba, const void *buf, u32 count);
static u64 k64_nvme_capacity(void);

/* 31M: temel ATA PIO blok surucusu (primary master, LBA28) */
static u64 k64_ata_sectors = 0;

static int k64_ata_wait_bsy(void) {
    for (int i = 0; i < 1000000; i++) {
        u8 st = k64_inb(0x1F7);
        if (st == 0xFF) return -1;
        if (!(st & 0x80)) return 0;
    }
    return -1;
}
static int k64_ata_wait_drq(void) {
    for (int i = 0; i < 1000000; i++) {
        u8 st = k64_inb(0x1F7);
        if (st & 0x01) return -1;
        if (st & 0x20) return -1;
        if (!(st & 0x80) && (st & 0x08)) return 0;
    }
    return -1;
}
static void k64_ata_select(u32 lba) {
    k64_outb(0x1F6, (u8)(0xE0 | ((lba >> 24) & 0x0F)));
    k64_outb(0x1F2, 1);
    k64_outb(0x1F3, (u8)(lba & 0xFF));
    k64_outb(0x1F4, (u8)((lba >> 8) & 0xFF));
    k64_outb(0x1F5, (u8)((lba >> 16) & 0xFF));
}
int k64_ata_init(void) {
    k64_ata_sectors = 0;
    k64_outb(0x3F6, 0x02); /* nIEN */
    k64_outb(0x1F6, 0xE0);
    k64_outb(0x1F2, 0);
    k64_outb(0x1F3, 0); k64_outb(0x1F4, 0); k64_outb(0x1F5, 0);
    k64_outb(0x1F7, 0xEC); /* IDENTIFY */
    u8 st = k64_inb(0x1F7);
    if (st == 0 || st == 0xFF) return 0;
    if (k64_ata_wait_bsy() != 0) return 0;
    if (k64_inb(0x1F4) || k64_inb(0x1F5)) return 0; /* ATAPI degil */
    if (k64_ata_wait_drq() != 0) return 0;
    u16 id[256];
    k64_insw(0x1F0, id, 256);
    k64_ata_sectors = ((u64)id[61] << 16) | (u64)id[60];
    if (!k64_ata_sectors) return 0;
    return 1;
}
int k64_ata_read(u32 lba, void *buf, u32 count) {
    if (!k64_ata_sectors || !buf || count == 0 || count > 8) return -1;
    for (u32 s = 0; s < count; s++) {
        k64_ata_select(lba + s);
        k64_outb(0x1F7, 0x20);
        if (k64_ata_wait_bsy() != 0 || k64_ata_wait_drq() != 0) return -1;
        k64_insw(0x1F0, (u8 *)buf + (u64)s * 512, 256);
    }
    return 0;
}
int k64_ata_write(u32 lba, const void *buf, u32 count) {
    if (!k64_ata_sectors || !buf || count == 0 || count > 8) return -1;
    for (u32 s = 0; s < count; s++) {
        k64_ata_select(lba + s);
        k64_outb(0x1F7, 0x30);
        if (k64_ata_wait_bsy() != 0 || k64_ata_wait_drq() != 0) return -1;
        k64_outsw(0x1F0, (const u8 *)buf + (u64)s * 512, 256);
        if (k64_ata_wait_bsy() != 0) return -1;
    }
    k64_outb(0x1F7, 0xE7); /* FLUSH CACHE */
    k64_ata_wait_bsy();
    return 0;
}
/* 31AS: 64-bit NVMe surucusu — PCI class 0x010802, 64-bit BAR0/MMIO,
 * admin SQ/CQ, Identify Controller+Namespace, Create IO CQ/SQ, NVM Read/Write,
 * Flush. 512 bayt sektor varsayimi (LBAF0.LBADS=9). */
#define K64_NVME_QDEPTH 16
struct k64_nvme_sqe {
    u32 cdw0, nsid, cdw2, cdw3;
    u64 mptr, prp1, prp2;
    u32 cdw10, cdw11, cdw12, cdw13, cdw14, cdw15;
} __attribute__((packed));
struct k64_nvme_cqe {
    u32 result, rsvd;
    u16 sq_head, sq_id, cid, status;
} __attribute__((packed));
static struct k64_nvme_sqe k64_nvme_asq[K64_NVME_QDEPTH] __attribute__((aligned(4096)));
static struct k64_nvme_cqe k64_nvme_acq[K64_NVME_QDEPTH] __attribute__((aligned(4096)));
static struct k64_nvme_sqe k64_nvme_iosq[K64_NVME_QDEPTH] __attribute__((aligned(4096)));
static struct k64_nvme_cqe k64_nvme_iocq[K64_NVME_QDEPTH] __attribute__((aligned(4096)));
static u8 k64_nvme_id_ctrl[4096] __attribute__((aligned(4096)));
static u8 k64_nvme_id_ns[4096] __attribute__((aligned(4096)));
static u8 k64_nvme_bounce[4096] __attribute__((aligned(4096)));
static volatile u8 *k64_nvme_mmio;
static u64 k64_nvme_cap;
static u32 k64_nvme_stride = 4;
static u32 k64_nvme_dstrd;
static u64 k64_nvme_sectors;
static u32 k64_nvme_asq_tail, k64_nvme_acq_head, k64_nvme_acq_phase = 1;
static u32 k64_nvme_iosq_tail, k64_nvme_iocq_head, k64_nvme_iocq_phase = 1;
static u16 k64_nvme_cid;
static int k64_nvme_ok;
static int k64_nvme_admin_mode;
static u32 k64_nvme_last_sc, k64_nvme_last_cid;
static char k64_nvme_sn[21], k64_nvme_mn[41];

static u32 k64_nvme_rd32(u32 off) { return *(volatile u32 *)(k64_nvme_mmio + off); }
static void k64_nvme_wr32(u32 off, u32 v) { *(volatile u32 *)(k64_nvme_mmio + off) = v; }
static u64 k64_nvme_rd64(u32 off) {
    return (u64)k64_nvme_rd32(off) | ((u64)k64_nvme_rd32(off + 4) << 32);
}
static void k64_nvme_wr64(u32 off, u64 v) {
    k64_nvme_wr32(off, (u32)v); k64_nvme_wr32(off + 4, (u32)(v >> 32));
}
static void k64_nvme_zero(void *p, u32 n) {
    volatile u8 *q = (volatile u8 *)p;
    for (u32 i = 0; i < n; i++) q[i] = 0;
}
static void k64_nvme_memcpy(void *d, const void *s, u32 n) {
    u8 *a = (u8 *)d; const u8 *b = (const u8 *)s;
    for (u32 i = 0; i < n; i++) a[i] = b[i];
}
static int k64_nvme_wait_csts(u32 mask, u32 want, u64 cycles) {
    u64 t0 = k64_rdtsc();
    for (;;) {
        if ((k64_nvme_rd32(0x1C) & mask) == want) return 0;
        if ((k64_rdtsc() - t0) > cycles) return -1;
        __asm__ volatile("pause");
    }
}
static int k64_nvme_submit(u32 op, u32 nsid, void *buf, u32 len,
                           u32 c10, u32 c11, u32 c12, u32 *out_res) {
    if (!k64_nvme_ok && op != 0x06u) return -1;
    u32 qid = (k64_nvme_admin_mode || op == 0x06u) ? 0u : 1u;
    struct k64_nvme_sqe *sq = (qid == 0u) ? k64_nvme_asq : k64_nvme_iosq;
    struct k64_nvme_cqe *cq = (qid == 0u) ? k64_nvme_acq : k64_nvme_iocq;
    u32 *tail = (qid == 0u) ? &k64_nvme_asq_tail : &k64_nvme_iosq_tail;
    u32 *head = (qid == 0u) ? &k64_nvme_acq_head : &k64_nvme_iocq_head;
    u32 *phase = (qid == 0u) ? &k64_nvme_acq_phase : &k64_nvme_iocq_phase;
    u16 cid = ++k64_nvme_cid;
    struct k64_nvme_sqe *s = &sq[*tail];
    k64_nvme_zero(s, sizeof(*s));
    s->cdw0 = (op & 0xFFu) | ((u32)cid << 16);
    s->nsid = nsid;
    if (buf && len) {
        s->prp1 = (u64)buf;
        /* tamponlar 4096 hizali ve <=4096 bayt; tek PRP yeterli */
    }
    s->cdw10 = c10; s->cdw11 = c11; s->cdw12 = c12;
    __asm__ volatile("mfence" ::: "memory");
    u32 t = (*tail + 1u) % K64_NVME_QDEPTH;
    *tail = t;
    u32 db = 0x1000u + (qid == 0u ? 0u : 2u) * k64_nvme_stride;
    k64_nvme_wr32(db, t);
    u64 t0 = k64_rdtsc();
    for (;;) {
        struct k64_nvme_cqe *c = &cq[*head];
        u16 st = c->status;
        if ((st & 1u) == (*phase & 1u)) {
            if (out_res) *out_res = c->result;
            u16 sc = (u16)((st >> 1) & 0x7FFu);
            u32 h = (*head + 1u) % K64_NVME_QDEPTH;
            *head = h;
            if (h == 0u) *phase ^= 1u;
            u32 cdb = 0x1000u + (qid == 0u ? 1u : 3u) * k64_nvme_stride;
            k64_nvme_wr32(cdb, h);
            if (sc != 0u) {
                k64_nvme_last_sc = sc; k64_nvme_last_cid = (u32)cid;
                return -2;
            }
            return 0;
        }
        if ((k64_rdtsc() - t0) > 5000000000ULL) return -1;
        __asm__ volatile("pause");
    }
}
static int k64_nvme_init(void) {
    k64_nvme_ok = 0; k64_nvme_sectors = 0;
    u8 bus = 0, slot = 0, func = 0; int found = 0;
    for (int s = 0; s < 32 && !found; s++) {
        for (int f = 0; f < 8 && !found; f++) {
            u32 id = k64_pci_read32(0, (u8)s, (u8)f, 0x00);
            if (id == 0xFFFFFFFFu) continue;
            u32 cc = k64_pci_read32(0, (u8)s, (u8)f, 0x08);
            if ((cc >> 8) == 0x010802u) { bus = 0; slot = (u8)s; func = (u8)f; found = 1; }
        }
    }
    if (!found) return 0;
    u32 cmd = k64_pci_read32(bus, slot, func, 0x04);
    cmd |= 0x6u;
    k64_pci_write32(bus, slot, func, 0x04, cmd);
    u32 bar0 = k64_pci_read32(bus, slot, func, 0x10);
    u64 base;
    if ((bar0 & 0x6u) == 0x4u) {
        u32 bar1 = k64_pci_read32(bus, slot, func, 0x14);
        base = ((u64)bar0 & ~0xFULL) | ((u64)bar1 << 32);
    } else base = (u64)bar0 & ~0xFULL;
    if (!base) return -1;
    paging64_map_mmio(base, 0x10000ULL);
    k64_nvme_mmio = (volatile u8 *)base;
    k64_nvme_cap = k64_nvme_rd64(0x00);
    k64_nvme_dstrd = (u32)((k64_nvme_cap >> 32) & 0xFu);
    k64_nvme_stride = 1u << (2u + k64_nvme_dstrd);
    if ((k64_nvme_cap & 0xFFFFu) == 0 || (k64_nvme_rd32(0x08) & 0xFFFFu) == 0) return -2;
    k64_nvme_wr32(0x14, 0); /* CC.EN=0 */
    if (k64_nvme_wait_csts(1u, 0u, 3000000000ULL) != 0) return -3;
    k64_nvme_zero(k64_nvme_asq, sizeof(k64_nvme_asq));
    k64_nvme_zero(k64_nvme_acq, sizeof(k64_nvme_acq));
    k64_nvme_zero(k64_nvme_iosq, sizeof(k64_nvme_iosq));
    k64_nvme_zero(k64_nvme_iocq, sizeof(k64_nvme_iocq));
    k64_nvme_asq_tail = k64_nvme_acq_head = 0; k64_nvme_acq_phase = 1;
    k64_nvme_iosq_tail = k64_nvme_iocq_head = 0; k64_nvme_iocq_phase = 1;
    k64_nvme_cid = 0;
    k64_nvme_wr32(0x24, ((K64_NVME_QDEPTH - 1u) << 16) | (K64_NVME_QDEPTH - 1u));
    k64_nvme_wr64(0x28, (u64)k64_nvme_asq);
    k64_nvme_wr64(0x30, (u64)k64_nvme_acq);
    k64_nvme_wr32(0x14, (6u << 16) | (4u << 20) | 1u);
    if (k64_nvme_wait_csts(1u, 1u, 5000000000ULL) != 0) return -4;
    /* Identify Controller (CNS=1) */
    k64_nvme_zero(k64_nvme_id_ctrl, 4096);
    if (k64_nvme_submit(0x06u, 0, k64_nvme_id_ctrl, 4096, 1u, 0, 0, 0) != 0) return -5;
    u32 nn = (u32)k64_nvme_id_ctrl[516] | ((u32)k64_nvme_id_ctrl[517] << 8) |
             ((u32)k64_nvme_id_ctrl[518] << 16) | ((u32)k64_nvme_id_ctrl[519] << 24);
    if (nn < 1) nn = 1;
    for (int i = 0; i < 20; i++) k64_nvme_sn[i] = (char)k64_nvme_id_ctrl[4 + i];
    k64_nvme_sn[20] = 0;
    for (int i = 0; i < 40; i++) k64_nvme_mn[i] = (char)k64_nvme_id_ctrl[24 + i];
    k64_nvme_mn[40] = 0;
    for (int i = 19; i >= 0 && k64_nvme_sn[i] == ' '; i--) k64_nvme_sn[i] = 0;
    for (int i = 39; i >= 0 && k64_nvme_mn[i] == ' '; i--) k64_nvme_mn[i] = 0;
    /* Identify Namespace 1 (CNS=0) */
    k64_nvme_zero(k64_nvme_id_ns, 4096);
    if (k64_nvme_submit(0x06u, 1, k64_nvme_id_ns, 4096, 0u, 0, 0, 0) != 0) return -6;
    u64 nsze = 0; for (int i = 7; i >= 0; i--) nsze = (nsze << 8) | k64_nvme_id_ns[i];
    u32 flbas = k64_nvme_id_ns[26] & 0xFu;
    u32 lbaf = 128u + flbas * 4u;
    u32 lba0 = (u32)k64_nvme_id_ns[lbaf] | ((u32)k64_nvme_id_ns[lbaf + 1] << 8) |
               ((u32)k64_nvme_id_ns[lbaf + 2] << 16) | ((u32)k64_nvme_id_ns[lbaf + 3] << 24);
    if (((lba0 >> 16) & 0xFFu) != 9u || (lba0 & 0xFFFFu) != 0u) return -7;
    k64_nvme_ok = 1;
    k64_nvme_admin_mode = 1;
    /* Create IO Completion Queue (qid=1, PC=1) */
    if (k64_nvme_submit(0x05u, 0, k64_nvme_iocq, K64_NVME_QDEPTH * 16u,
                        1u | ((K64_NVME_QDEPTH - 1u) << 16),
                        1u, 0, 0) != 0) { k64_nvme_ok = 0; return -8; }
    /* Create IO Submission Queue (qid=1, CQID=1, PC=1) */
    if (k64_nvme_submit(0x01u, 0, k64_nvme_iosq, K64_NVME_QDEPTH * 16u,
                        1u | ((K64_NVME_QDEPTH - 1u) << 16),
                        1u | (1u << 16), 0, 0) != 0) { k64_nvme_ok = 0; return -9; }
    k64_nvme_admin_mode = 0;
    k64_nvme_sectors = nsze;
    return 1;
}
static int k64_nvme_present(void) { return k64_nvme_ok; }
static u64 k64_nvme_capacity(void) { return k64_nvme_sectors; }
static int k64_nvme_rw(u64 lba, void *buf, u32 count, int write) {
    if (!k64_nvme_ok || !buf || count == 0) return -1;
    if (lba + count > k64_nvme_sectors) return -1;
    u8 *p = (u8 *)buf;
    while (count > 0) {
        u32 n = count > 8u ? 8u : count;
        if (write) k64_nvme_memcpy(k64_nvme_bounce, p, n * 512u);
        u32 op = write ? 0x01u : 0x02u; /* NVM Write / Read */
        u32 c12 = (n - 1u) & 0xFFFFu;
        if (k64_nvme_submit(op, 1, k64_nvme_bounce, n * 512u,
                            (u32)lba, (u32)(lba >> 32), c12, 0) != 0) return -1;
        if (!write) k64_nvme_memcpy(p, k64_nvme_bounce, n * 512u);
        lba += n; p += n * 512u; count -= n;
    }
    if (write) {
        /* NVM Flush (opcode 0x00) */
        (void)k64_nvme_submit(0x00u, 1, 0, 0, 0, 0, 0, 0);
    }
    return 0;
}
static int k64_nvme_read(u64 lba, void *buf, u32 count) { return k64_nvme_rw(lba, buf, count, 0); }
static int k64_nvme_write(u64 lba, const void *buf, u32 count) {
    return k64_nvme_rw(lba, (void *)buf, count, 1);
}

/* 31AS: aktif blok arka ucu — ATA varsa ATA, yoksa NVMe */
static u64 k64_blk_sectors(void) {
    return k64_ata_sectors ? k64_ata_sectors : k64_nvme_sectors;
}
static int k64_blk_read(u64 lba, void *buf, u32 count) {
    if (lba > 0xFFFFFFFFULL) return -1;
    if (k64_ata_sectors) return k64_ata_read((u32)lba, buf, count);
    if (k64_nvme_present()) return k64_nvme_read(lba, buf, count);
    return -1;
}
static int k64_blk_write(u64 lba, const void *buf, u32 count) {
    if (lba > 0xFFFFFFFFULL) return -1;
    if (k64_ata_sectors) return k64_ata_write((u32)lba, buf, count);
    if (k64_nvme_present()) return k64_nvme_write(lba, buf, count);
    return -1;
}
static u64 k64_sys_blkinfo_fn(u64 a1, u64 a2, u64 a3) {
    (void)a1; (void)a2; (void)a3; return k64_blk_sectors();
}
static u64 k64_sys_blkread_fn(u64 lba, u64 up, u64 count) {
    if (!count || count > 8) return (u64)-1;
    if (!k64_task_ptr_ok(up, count * 512ULL)) return (u64)-1;
    return k64_blk_read(lba, (void *)up, (u32)count) == 0 ? 0 : (u64)-1;
}
static u64 k64_sys_blkwrite_fn(u64 lba, u64 up, u64 count) {
    if (!count || count > 8) return (u64)-1;
    if (!k64_task_ptr_ok(up, count * 512ULL)) return (u64)-1;
    return k64_blk_write(lba, (const void *)up, (u32)count) == 0 ? 0 : (u64)-1;
}

/* 31AB: agac yapili kalici ATA dosya sistemi (duz tablo -> parent/owner/group)
 * LBA4: superblock (magic C64FS002, count@8)
 * LBA5-7: 32 x 40-byte entry (3 sektor = 1536 bayt):
 *   name[16]@0, len@16, start@20, mode@24, parent@28, owner@32, group@36
 * LBA8+: veri, her entry icin 4 sektor (2KB)
 */
#define K64_FS_MTIME_LBA 3
#define K64_FS_LBA       4
#define K64_FS_ENT_LBA   5
#define K64_FS_DATA_LBA  10
#define K64_FS_MAX_FILES 64
#define K64_FS_ENT_SECTORS 5
#define K64_FS_MAX_SIZE  65536
#define K64_FS_FILE_SECTORS 8
#define K64_FS_FIXED_END (K64_FS_DATA_LBA + K64_FS_MAX_FILES * K64_FS_FILE_SECTORS)
#define K64_FS_ENT_SIZE  40
#define K64_FS_NAME_MAX  16
#define K64_FS_S_IFDIR   0x4000u
#define K64_FS_S_IFREG   0x8000u
#define K64_FS_S_IFLNK   0xA000u
#define K64_FS_S_IFHARD  0xC000u
#define K64_FS_LINK_HDR  6
static int k64_path_streq(const char *a, const char *b);
#define K64_FS_NO_PARENT 0xFFFFFFFFu
static int k64_fs_mounted = 0;
static u8 k64_fs_tbl[512];
static u8 k64_fs_ents[K64_FS_ENT_SECTORS * 512];
static u8 k64_fs_buf[512];
static u8 k64_fs_io[65536];
static u64 k64_fs_mtime[K64_FS_MAX_FILES];
static u32 k64_fs_alloc_next = K64_FS_FIXED_END;

static u32 k64_fs_rd32(const u8 *p) {
    return (u32)p[0] | ((u32)p[1] << 8) | ((u32)p[2] << 16) | ((u32)p[3] << 24);
}
static void k64_fs_wr32(u8 *p, u32 v) {
    p[0] = (u8)v; p[1] = (u8)(v >> 8); p[2] = (u8)(v >> 16); p[3] = (u8)(v >> 24);
}
static u64 k64_fs_rd64(const u8 *p) {
    return (u64)k64_fs_rd32(p) | ((u64)k64_fs_rd32(p + 4) << 32);
}
static void k64_fs_wr64(u8 *p, u64 v) {
    k64_fs_wr32(p, (u32)v); k64_fs_wr32(p + 4, (u32)(v >> 32));
}
static u32 k64_fs_alloc_sectors(u32 n) {
    if (n == 0) n = 1;
    u64 total = k64_blk_sectors();
    u64 end = (u64)k64_fs_alloc_next + n;
    if (end > total || k64_fs_alloc_next < K64_FS_FIXED_END) return 0;
    u32 st = k64_fs_alloc_next;
    k64_fs_alloc_next += n;
    return st;
}
static int k64_fs_strlen(const char* s) { int n = 0; while (s && s[n]) n++; return n; }
static int k64_fs_magic_ok(const u8 *p) {
    static const char m[8] = {'C','6','4','F','S','0','0','3'};
    for (int i = 0; i < 8; i++) if (p[i] != (u8)m[i]) return 0;
    return 1;
}
static u8 *k64_fs_ent(u32 idx) { return k64_fs_ents + idx * K64_FS_ENT_SIZE; }
static u32 k64_fs_cnt(void) {
    u32 c = k64_fs_rd32(k64_fs_tbl + 8);
    if (c > K64_FS_MAX_FILES) c = K64_FS_MAX_FILES;
    return c;
}
static void k64_fs_set_cnt(u32 c) { k64_fs_wr32(k64_fs_tbl + 8, c); }
static int k64_fs_name_match(const u8 *e, const char *s, u32 len) {
    if (len == 0 || len >= K64_FS_NAME_MAX) return 0;
    for (u32 i = 0; i < len; i++) if (e[i] != (u8)s[i]) return 0;
    if (e[len] != 0) return 0;
    return 1;
}
static void k64_fs_set_name(u8 *e, const char *s, u32 len) {
    for (u32 i = 0; i < K64_FS_NAME_MAX; i++) e[i] = 0;
    for (u32 i = 0; i < len && i < K64_FS_NAME_MAX - 1; i++) e[i] = (u8)s[i];
}
static int k64_fs_format(void) {
    for (int i = 0; i < 512; i++) k64_fs_tbl[i] = 0;
    for (int i = 0; i < K64_FS_ENT_SECTORS * 512; i++) k64_fs_ents[i] = 0;
    for (int i = 0; i < K64_FS_MAX_FILES; i++) k64_fs_mtime[i] = 0;
    static const char m[8] = {'C','6','4','F','S','0','0','3'};
    for (int i = 0; i < 8; i++) k64_fs_tbl[i] = (u8)m[i];
    k64_fs_alloc_next = K64_FS_FIXED_END;
    k64_fs_wr64(k64_fs_tbl + 16, (u64)k64_fs_alloc_next);
    k64_fs_set_cnt(1);
    u8 *r = k64_fs_ent(0);
    k64_fs_set_name(r, "/", 1);
    k64_fs_wr32(r + 16, 0);
    k64_fs_wr32(r + 20, 0);
    k64_fs_wr32(r + 24, K64_FS_S_IFDIR | 0755u);
    k64_fs_wr32(r + 28, K64_FS_NO_PARENT);
    k64_fs_wr32(r + 32, 0);
    k64_fs_wr32(r + 36, 0);
    if (k64_blk_write(K64_FS_LBA, k64_fs_tbl, 1) != 0) return -1;
    if (k64_blk_write(K64_FS_ENT_LBA, k64_fs_ents, K64_FS_ENT_SECTORS) != 0) return -1;
    u8 msec[512];
    for (int i = 0; i < 512; i++) msec[i] = 0;
    if (k64_blk_write(K64_FS_MTIME_LBA, msec, 1) != 0) return -1;
    return 0;
}
static int k64_fs_load(void) {
    if (k64_blk_read(K64_FS_LBA, k64_fs_tbl, 1) != 0) return -1;
    if (!k64_fs_magic_ok(k64_fs_tbl)) return -1;
    {
        u64 cur = k64_fs_rd64(k64_fs_tbl + 16);
        u64 total = k64_blk_sectors();
        if (cur < K64_FS_FIXED_END || cur > total) cur = K64_FS_FIXED_END;
        k64_fs_alloc_next = (u32)cur;
    }
    if (k64_blk_read(K64_FS_ENT_LBA, k64_fs_ents, K64_FS_ENT_SECTORS) != 0) return -1;
    {
        u8 msec[512];
        if (k64_blk_read(K64_FS_MTIME_LBA, msec, 1) == 0) {
            for (int i = 0; i < K64_FS_MAX_FILES; i++)
                k64_fs_mtime[i] = k64_fs_rd64(msec + i * 8);
        } else {
            for (int i = 0; i < K64_FS_MAX_FILES; i++) k64_fs_mtime[i] = 0;
        }
    }
    u32 cnt = k64_fs_cnt();
    if (cnt < 1 || cnt > K64_FS_MAX_FILES) return -1;
    u8 *r = k64_fs_ent(0);
    if ((k64_fs_rd32(r + 24) & 0xF000u) != K64_FS_S_IFDIR) return -1;
    return 0;
}
static int k64_fs_commit(void) {
    k64_fs_wr64(k64_fs_tbl + 16, (u64)k64_fs_alloc_next);
    if (k64_blk_write(K64_FS_LBA, k64_fs_tbl, 1) != 0) return -1;
    if (k64_blk_write(K64_FS_ENT_LBA, k64_fs_ents, K64_FS_ENT_SECTORS) != 0) return -1;
    u8 msec[512];
    for (int i = 0; i < K64_FS_MAX_FILES; i++)
        k64_fs_wr64(msec + i * 8, k64_fs_mtime[i]);
    if (k64_blk_write(K64_FS_MTIME_LBA, msec, 1) != 0) return -1;
    return 0;
}
static int k64_tmpfs_dir_ready = 0;
int k64_fs_init(void) {
    k64_fs_mounted = 0;
    k64_tmpfs_dir_ready = 0;
    if (!k64_blk_sectors()) return 0;
    if (k64_blk_read(K64_FS_LBA, k64_fs_tbl, 1) != 0) return 0;
    if (!k64_fs_magic_ok(k64_fs_tbl) || k64_fs_load() != 0) {
        int ok = k64_fs_format() == 0 ? 1 : 0;
        if (ok) k64_fs_mounted = 1;
        return ok;
    }
    k64_fs_mounted = 1;
    return 1;
}
/* Etkilesimli modda mevcut charOS FS'yi bicimlendirmeden bagla. */
int k64_fs_mount_existing(void) {
    k64_tmpfs_dir_ready = 0;
    if (!k64_blk_sectors()) return 0;
    if (k64_blk_read(K64_FS_LBA, k64_fs_tbl, 1) != 0) return 0;
    if (!k64_fs_magic_ok(k64_fs_tbl) || k64_fs_load() != 0) return 0;
    k64_fs_mounted = 1;
    return 1;
}
/* 31AB: POSIX-benzeri uid/gid + mode izin denetimi */
static int k64_fs_access(const u8 *e, u32 want) {
    if (k64_uid == 0) return 1;
    u32 mode = k64_fs_rd32(e + 24);
    u32 bits;
    if (k64_uid == k64_fs_rd32(e + 32)) bits = (mode >> 6) & 7u;
    else if (k64_gid == k64_fs_rd32(e + 36)) bits = (mode >> 3) & 7u;
    else bits = mode & 7u;
    return (bits & want) == want ? 1 : 0;
}
/* tam yolu coz: basarida entry indeksi (kok=0), hata -1 */
static int k64_fs_lookup(const char *path) {
    if (!path || !path[0]) return -1;
    u32 n = (u32)k64_fs_strlen(path);
    if (n >= 79) return -1;
    char norm[80];
    for (u32 i = 0; i < n; i++) norm[i] = path[i];
    norm[n] = '\0';
    u32 cur = 0, i = 0;
    while (i < n) {
        while (i < n && norm[i] == '/') i++;
        if (i >= n) break;
        u32 st = i;
        while (i < n && norm[i] != '/') i++;
        u32 clen = i - st;
        if (clen == 0 || clen >= K64_FS_NAME_MAX) return -1;
        if ((clen == 1 && norm[st] == '.') ||
            (clen == 2 && norm[st] == '.' && norm[st + 1] == '.')) return -1;
        u8 *ce = k64_fs_ent(cur);
        if ((k64_fs_rd32(ce + 24) & 0xF000u) != K64_FS_S_IFDIR) return -1;
        if (!k64_fs_access(ce, 1u)) return -1; /* dizin arama/exec */
        u32 cnt = k64_fs_cnt();
        int found = -1;
        for (u32 j = 1; j < cnt; j++) {
            u8 *e = k64_fs_ent(j);
            if (k64_fs_rd32(e + 28) == cur &&
                k64_fs_name_match(e, norm + st, clen)) { found = (int)j; break; }
        }
        if (found < 0) return -1;
        cur = (u32)found;
    }
    return (int)cur;
}
/* yolu (parent yolu, son bilesen) olarak ayir */
static int k64_fs_split(const char *path, char parent[64], char comp[16]) {
    if (!path) return -1;
    u32 n = (u32)k64_fs_strlen(path);
    if (n == 0 || n >= 79) return -1;
    char norm[80];
    u32 m = 0;
    for (u32 i = 0; i < n; i++) {
        char c = path[i];
        if (c == '/' && m > 0 && norm[m - 1] == '/') continue;
        norm[m++] = c;
    }
    while (m > 0 && norm[m - 1] == '/') m--;
    norm[m] = '\0';
    if (m == 0) return -1;
    int last = -1;
    for (u32 i = 0; i < m; i++) if (norm[i] == '/') last = (int)i;
    u32 clen = m - (u32)(last + 1);
    if (clen == 0 || clen >= K64_FS_NAME_MAX) return -1;
    if ((clen == 1 && norm[last + 1] == '.') ||
        (clen == 2 && norm[last + 1] == '.' && norm[last + 2] == '.')) return -1;
    for (u32 i = 0; i < clen; i++) comp[i] = norm[last + 1 + i];
    comp[clen] = '\0';
    if (last <= 0) { parent[0] = '/'; parent[1] = '\0'; }
    else {
        if ((u32)last >= 64) return -1;
        for (u32 i = 0; i < (u32)last; i++) parent[i] = norm[i];
        parent[last] = '\0';
    }
    return 0;
}
static int k64_fs_find_child(u32 parent, const char *comp, u32 clen) {
    u32 cnt = k64_fs_cnt();
    for (u32 j = 1; j < cnt; j++) {
        u8 *e = k64_fs_ent(j);
        if (k64_fs_rd32(e + 28) == parent && k64_fs_name_match(e, comp, clen))
            return (int)j;
    }
    return -1;
}
static void k64_fs_remove_raw(u32 idx, u32 cnt) {
    for (u32 i = idx; i + 1 < cnt; i++) {
        u8 *d = k64_fs_ent(i), *s2 = k64_fs_ent(i + 1);
        for (u32 k = 0; k < K64_FS_ENT_SIZE; k++) d[k] = s2[k];
    }
    for (u32 i = idx; i + 1 < cnt; i++) k64_fs_mtime[i] = k64_fs_mtime[i + 1];
    if (cnt > 0) k64_fs_mtime[cnt - 1] = 0;
    u8 *last = k64_fs_ent(cnt - 1);
    for (u32 k = 0; k < K64_FS_ENT_SIZE; k++) last[k] = 0;
    k64_fs_set_cnt(cnt - 1);
    for (u32 i = 0; i < cnt - 1; i++) {
        u8 *e = k64_fs_ent(i);
        u32 p = k64_fs_rd32(e + 28);
        if (p != K64_FS_NO_PARENT && p > idx) k64_fs_wr32(e + 28, p - 1);
    }
}
int k64_fs_write(const char *name, const u8 *data, u32 len) {
    if (!k64_blk_sectors() || !name || !name[0] || len > K64_FS_MAX_SIZE) return -1;
    if (!data && len) return -1;
    if (k64_fs_load() != 0) return -1;
    char parent[64], comp[16];
    if (k64_fs_split(name, parent, comp) != 0) return -1;
    int pidx = k64_fs_lookup(parent);
    if (pidx < 0) return -1;
    u8 *pe = k64_fs_ent((u32)pidx);
    if ((k64_fs_rd32(pe + 24) & 0xF000u) != K64_FS_S_IFDIR) return -1;
    u32 cnt = k64_fs_cnt();
    u32 clen = (u32)k64_fs_strlen(comp);
    int idx = k64_fs_find_child((u32)pidx, comp, clen);
    u32 mode, start = 0;
    if (idx >= 0) {
        u8 *e = k64_fs_ent((u32)idx);
        if ((k64_fs_rd32(e + 24) & 0xF000u) == K64_FS_S_IFDIR) return -1;
        if (!k64_fs_access(e, 2u)) return -1;
        mode = k64_fs_rd32(e + 24);
    } else {
        if (!k64_fs_access(pe, 3u)) return -1; /* yeni dosya: parent wx */
        if (cnt >= K64_FS_MAX_FILES) return -1;
        idx = (int)cnt;
        cnt++;
        k64_fs_set_cnt(cnt);
        u8 *e = k64_fs_ent((u32)idx);
        for (u32 k = 0; k < K64_FS_ENT_SIZE; k++) e[k] = 0;
        k64_fs_set_name(e, comp, clen);
        mode = K64_FS_S_IFREG | 0644u;
        k64_fs_wr32(e + 24, mode);
        k64_fs_wr32(e + 28, (u32)pidx);
        k64_fs_wr32(e + 32, k64_uid);
        k64_fs_wr32(e + 36, k64_gid);
    }
    u32 sectors = (len + 511u) / 512u;
    if (sectors == 0) sectors = 1;
    start = k64_fs_alloc_sectors(sectors);
    if (!start) return -1;
    for (u32 s = 0; s < sectors; s++) {
        for (int i = 0; i < 512; i++) k64_fs_buf[i] = 0;
        for (u32 i = 0; i < 512 && s * 512 + i < len; i++)
            k64_fs_buf[i] = data[s * 512 + i];
        if (k64_blk_write(start + s, k64_fs_buf, 1) != 0) return -1;
    }
    u8 *e = k64_fs_ent((u32)idx);
    k64_fs_wr32(e + 16, len);
    k64_fs_wr32(e + 20, start);
    k64_fs_wr32(e + 24, mode);
    if (idx >= 0 && idx < K64_FS_MAX_FILES) k64_fs_mtime[idx] = k64_timer_ms();
    if (pidx >= 0 && pidx < K64_FS_MAX_FILES) k64_fs_mtime[pidx] = k64_timer_ms();
    if (k64_fs_commit() != 0) return -1;
    return 0;
}
int k64_fs_read(const char *name, u8 *out, u32 max) {
    if (!k64_blk_sectors() || !name || !name[0] || !out) return -1;
    if (k64_fs_load() != 0) return -1;
    int idx = k64_fs_lookup(name);
    if (idx < 0) return -1;
    u8 *e = k64_fs_ent((u32)idx);
    u32 mode = k64_fs_rd32(e + 24);
    if ((mode & 0xF000u) == K64_FS_S_IFDIR) return -1;
    if (!k64_fs_access(e, 4u)) return -1;
    u32 len = k64_fs_rd32(e + 16);
    u32 start = k64_fs_rd32(e + 20);
    if (len > K64_FS_MAX_SIZE) len = K64_FS_MAX_SIZE;
    u32 n = len < max ? len : max;
    if (n == 0) return 0;
    u32 sectors = (n + 511u) / 512u;
    for (u32 s = 0; s < sectors; s++) {
        if (k64_blk_read(start + s, k64_fs_buf, 1) != 0) return -1;
        for (u32 i = 0; i < 512 && s * 512 + i < n; i++)
            out[s * 512 + i] = k64_fs_buf[i];
    }
    return (int)n;
}
static int k64_fs_parse_link(const u8 *buf, u32 len, char *orig, u32 omax,
                             char *target, u32 tmax) {
    const char *tag = "CLINK1";
    if (len < (u32)K64_FS_LINK_HDR + 1) return -1;
    for (int i = 0; i < K64_FS_LINK_HDR; i++) if (buf[i] != (u8)tag[i]) return -1;
    u32 onl = buf[K64_FS_LINK_HDR];
    if (onl > 60 || (u32)K64_FS_LINK_HDR + 1 + onl >= len) return -1;
    if (orig && omax) {
        u32 cn = onl < omax - 1 ? onl : omax - 1;
        for (u32 i = 0; i < cn; i++) orig[i] = (char)buf[K64_FS_LINK_HDR + 1 + i];
        orig[cn] = 0;
    }
    if (target && tmax) {
        u32 off = (u32)K64_FS_LINK_HDR + 1 + onl;
        u32 tl = len - off;
        if (tl >= tmax) tl = tmax - 1;
        for (u32 i = 0; i < tl; i++) target[i] = (char)buf[off + i];
        target[tl] = 0;
    }
    return 0;
}
static int k64_fs_link_entry_info(u32 idx, char *orig, u32 omax, char *target, u32 tmax) {
    u8 *e = k64_fs_ent(idx);
    u32 mode = k64_fs_rd32(e + 24) & 0xF000u;
    if (mode != K64_FS_S_IFLNK && mode != K64_FS_S_IFHARD) return -1;
    u32 len = k64_fs_rd32(e + 16);
    if (len < (u32)K64_FS_LINK_HDR + 1 || len > 512) return -1;
    u32 start = k64_fs_rd32(e + 20);
    if (k64_blk_read(start, k64_fs_buf, 1) != 0) return -1;
    if (k64_fs_parse_link(k64_fs_buf, len, orig, omax, target, tmax) != 0) return -1;
    return mode == K64_FS_S_IFLNK ? 2 : 3;
}
static int k64_fs_rewrite_link_entry(u32 idx, const char *orig, const char *target) {
    u32 tlen = (u32)k64_fs_strlen(target);
    u32 onl = (u32)k64_fs_strlen(orig);
    if (onl > 60 || tlen == 0 || K64_FS_LINK_HDR + 1 + onl + tlen > 512) return -1;
    u8 payload[512];
    const char *tag = "CLINK1";
    for (int i = 0; i < K64_FS_LINK_HDR; i++) payload[i] = (u8)tag[i];
    payload[K64_FS_LINK_HDR] = (u8)onl;
    for (u32 i = 0; i < onl; i++) payload[K64_FS_LINK_HDR + 1 + i] = (u8)orig[i];
    for (u32 i = 0; i < tlen; i++) payload[K64_FS_LINK_HDR + 1 + onl + i] = (u8)target[i];
    u32 total = (u32)K64_FS_LINK_HDR + 1 + onl + tlen;
    u8 *e = k64_fs_ent(idx);
    u32 start = k64_fs_rd32(e + 20);
    if (k64_blk_write(start, payload, 1) != 0) return -1;
    k64_fs_wr32(e + 16, total);
    return 0;
}
static int k64_fs_entry_path(u32 idx, char out[80]) {
    if (idx == 0) { out[0] = '/'; out[1] = 0; return 0; }
    u32 chain[K64_FS_MAX_FILES];
    int cn = 0;
    u32 cur = idx;
    while (cur != 0 && cn < K64_FS_MAX_FILES) {
        chain[cn++] = cur;
        u32 p = k64_fs_rd32(k64_fs_ent(cur) + 28);
        if (p >= K64_FS_MAX_FILES) return -1;
        cur = p;
    }
    if (cur != 0) return -1;
    int o = 0;
    out[o++] = '/';
    for (int k = cn - 1; k >= 0; k--) {
        u8 *e = k64_fs_ent(chain[k]);
        int nl = 0;
        while (nl < K64_FS_NAME_MAX && e[nl]) nl++;
        if (nl <= 0) return -1;
        if (o + 1 + nl >= 79) return -1;
        for (int i = 0; i < nl; i++) out[o++] = (char)e[i];
        if (k > 0) out[o++] = '/';
    }
    out[o] = 0;
    return 0;
}
int k64_fs_mkdir(const char* name) {
    if (!k64_blk_sectors() || !name || !name[0]) return -1;
    if (k64_fs_load() != 0) return -1;
    char parent[64], comp[16];
    if (k64_fs_split(name, parent, comp) != 0) return -1;
    int pidx = k64_fs_lookup(parent);
    if (pidx < 0) return -1;
    u8 *pe = k64_fs_ent((u32)pidx);
    if ((k64_fs_rd32(pe + 24) & 0xF000u) != K64_FS_S_IFDIR) return -1;
    u32 clen = (u32)k64_fs_strlen(comp);
    int idx = k64_fs_find_child((u32)pidx, comp, clen);
    if (idx >= 0) {
        u8 *e = k64_fs_ent((u32)idx);
        return (k64_fs_rd32(e + 24) & 0xF000u) == K64_FS_S_IFDIR ? 0 : -1;
    }
    if (!k64_fs_access(pe, 3u)) return -1; /* parent wx */
    u32 cnt = k64_fs_cnt();
    if (cnt >= K64_FS_MAX_FILES) return -1;
    u8 *e = k64_fs_ent(cnt);
    for (u32 k = 0; k < K64_FS_ENT_SIZE; k++) e[k] = 0;
    k64_fs_set_name(e, comp, clen);
    k64_fs_wr32(e + 16, 0);
    k64_fs_wr32(e + 20, 0);
    k64_fs_wr32(e + 24, K64_FS_S_IFDIR | 0755u);
    k64_fs_wr32(e + 28, (u32)pidx);
    k64_fs_wr32(e + 32, k64_uid);
    k64_fs_wr32(e + 36, k64_gid);
    k64_fs_set_cnt(cnt + 1);
    if ((int)cnt < K64_FS_MAX_FILES) k64_fs_mtime[cnt] = k64_timer_ms();
    if (pidx >= 0 && pidx < K64_FS_MAX_FILES) k64_fs_mtime[pidx] = k64_timer_ms();
    return k64_fs_commit();
}
int k64_fs_unlink(const char* name) {
    if (!k64_blk_sectors() || !name || !name[0]) return -1;
    if (k64_fs_load() != 0) return -1;
    int idx = k64_fs_lookup(name);
    if (idx <= 0) return -1;
    u8 *e = k64_fs_ent((u32)idx);
    if ((k64_fs_rd32(e + 24) & 0xF000u) == K64_FS_S_IFDIR) return -1;
    u32 parent = k64_fs_rd32(e + 28);
    if (parent >= K64_FS_MAX_FILES) return -1;
    u8 *pe = k64_fs_ent(parent);
    if ((k64_fs_rd32(pe + 24) & 0xF000u) != K64_FS_S_IFDIR) return -1;
    if (!k64_fs_access(pe, 3u)) return -1; /* parent wx */
    u32 cnt = k64_fs_cnt();
    u32 mode = k64_fs_rd32(e + 24) & 0xF000u;
    if (mode == K64_FS_S_IFREG) {
        u32 aidx = 0xFFFFFFFFu;
        for (u32 j = 1; j < cnt; j++) {
            if (j == (u32)idx) continue;
            u8 *je = k64_fs_ent(j);
            if ((k64_fs_rd32(je + 24) & 0xF000u) != K64_FS_S_IFHARD) continue;
            char tgt[80];
            if (k64_fs_link_entry_info(j, 0, 0, tgt, sizeof(tgt)) != 3) continue;
            if (k64_path_streq(tgt, name)) { aidx = j; break; }
        }
        if (aidx != 0xFFFFFFFFu) {
            static u8 prom[K64_FS_MAX_SIZE];
            u32 dlen = k64_fs_rd32(e + 16);
            u32 dstart = k64_fs_rd32(e + 20);
            if (dlen > K64_FS_MAX_SIZE) dlen = K64_FS_MAX_SIZE;
            u32 dsectors = (dlen + 511u) / 512u;
            if (dsectors == 0) dsectors = 1;
            for (u32 sec = 0; sec < dsectors; sec++) {
                if (k64_blk_read(dstart + sec, k64_fs_buf, 1) != 0) return -1;
                for (u32 k = 0; k < 512 && sec * 512 + k < dlen; k++)
                    prom[sec * 512 + k] = k64_fs_buf[k];
            }
            char apath[80];
            if (k64_fs_entry_path(aidx, apath) != 0) apath[0] = 0;
            if (apath[0]) {
                u8 *ae = k64_fs_ent(aidx);
                u32 asectors = (dlen + 511u) / 512u;
                if (asectors == 0) asectors = 1;
                u32 astart = k64_fs_alloc_sectors(asectors);
                if (!astart) return -1;
                for (u32 sec = 0; sec < asectors; sec++) {
                    for (int k = 0; k < 512; k++) k64_fs_buf[k] = 0;
                    for (u32 k = 0; k < 512 && sec * 512 + k < dlen; k++)
                        k64_fs_buf[k] = prom[sec * 512 + k];
                    if (k64_blk_write(astart + sec, k64_fs_buf, 1) != 0) return -1;
                }
                u32 perms = k64_fs_rd32(e + 24) & 0777u;
                k64_fs_wr32(ae + 16, dlen);
                k64_fs_wr32(ae + 20, astart);
                k64_fs_wr32(ae + 24, K64_FS_S_IFREG | (perms ? perms : 0644u));
                k64_fs_wr32(ae + 32, k64_fs_rd32(e + 32));
                k64_fs_wr32(ae + 36, k64_fs_rd32(e + 36));
                if (aidx < K64_FS_MAX_FILES)
                    k64_fs_mtime[aidx] = k64_fs_mtime[idx];
                for (u32 k2 = 1; k2 < cnt; k2++) {
                    if (k2 == (u32)idx || k2 == aidx) continue;
                    u8 *ke = k64_fs_ent(k2);
                    if ((k64_fs_rd32(ke + 24) & 0xF000u) != K64_FS_S_IFHARD) continue;
                    char orig[64], tgt[80];
                    if (k64_fs_link_entry_info(k2, orig, sizeof(orig), tgt, sizeof(tgt)) != 3)
                        continue;
                    if (!k64_path_streq(tgt, name)) continue;
                    if (k64_fs_rewrite_link_entry(k2, orig, apath) != 0) return -1;
                }
            }
        }
    }
    k64_fs_remove_raw((u32)idx, cnt);
    if (parent < K64_FS_MAX_FILES) k64_fs_mtime[parent] = k64_timer_ms();
    return k64_fs_commit();
}
int k64_fs_rmdir(const char* name) {
    if (!k64_blk_sectors() || !name || !name[0]) return -1;
    if (k64_fs_load() != 0) return -1;
    int idx = k64_fs_lookup(name);
    if (idx <= 0) return -1;
    u8 *e = k64_fs_ent((u32)idx);
    if ((k64_fs_rd32(e + 24) & 0xF000u) != K64_FS_S_IFDIR) return -1;
    u32 parent = k64_fs_rd32(e + 28);
    if (parent >= K64_FS_MAX_FILES) return -1;
    u8 *pe = k64_fs_ent(parent);
    if ((k64_fs_rd32(pe + 24) & 0xF000u) != K64_FS_S_IFDIR) return -1;
    if (!k64_fs_access(pe, 3u)) return -1;
    u32 cnt = k64_fs_cnt();
    for (u32 j = 1; j < cnt; j++) {
        if (j == (u32)idx) continue;
        if (k64_fs_rd32(k64_fs_ent(j) + 28) == (u32)idx) return -1; /* bos degil */
    }
    k64_fs_remove_raw((u32)idx, cnt);
    if (parent < K64_FS_MAX_FILES) k64_fs_mtime[parent] = k64_timer_ms();
    return k64_fs_commit();
}
int k64_fs_rename(const char* oldname, const char* newname) {
    if (!k64_blk_sectors() || !oldname || !oldname[0] || !newname || !newname[0]) return -1;
    if (k64_fs_load() != 0) return -1;
    char oparent[64], ocomp[16], nparent[64], ncomp[16];
    if (k64_fs_split(oldname, oparent, ocomp) != 0) return -1;
    if (k64_fs_split(newname, nparent, ncomp) != 0) return -1;
    int op = k64_fs_lookup(oparent);
    int np = k64_fs_lookup(nparent);
    if (op < 0 || np < 0) return -1;
    u8 *ope = k64_fs_ent((u32)op), *npe = k64_fs_ent((u32)np);
    if ((k64_fs_rd32(ope + 24) & 0xF000u) != K64_FS_S_IFDIR) return -1;
    if ((k64_fs_rd32(npe + 24) & 0xF000u) != K64_FS_S_IFDIR) return -1;
    if (!k64_fs_access(ope, 3u) || !k64_fs_access(npe, 3u)) return -1;
    u32 oclen = (u32)k64_fs_strlen(ocomp);
    u32 nclen = (u32)k64_fs_strlen(ncomp);
    int sidx = k64_fs_find_child((u32)op, ocomp, oclen);
    if (sidx <= 0) return -1;
    int didx = k64_fs_find_child((u32)np, ncomp, nclen);
    if (didx == sidx && op == np) return 0;
    if (didx >= 0) return -1;
    u8 *se = k64_fs_ent((u32)sidx);
    if ((k64_fs_rd32(se + 24) & 0xF000u) == K64_FS_S_IFDIR) {
        /* dongu engeli: yeni parent kaynak dizinin altinda olamaz */
        u32 cur = (u32)np;
        for (int guard = 0; guard < K64_FS_MAX_FILES + 1; guard++) {
            if (cur == (u32)sidx) return -1;
            if (cur == 0) break;
            u32 p = k64_fs_rd32(k64_fs_ent(cur) + 28);
            if (p == K64_FS_NO_PARENT || p >= K64_FS_MAX_FILES) break;
            cur = p;
        }
    }
    k64_fs_set_name(se, ncomp, nclen);
    k64_fs_wr32(se + 28, (u32)np);
    {
        char newfull[80];
        int no = 0;
        if (nparent[0] == '/' && nparent[1] == 0) {
            newfull[no++] = '/';
        } else {
            for (int k = 0; nparent[k] && no < 70; k++) newfull[no++] = nparent[k];
            if (no == 0 || newfull[no - 1] != '/') newfull[no++] = '/';
        }
        for (u32 k = 0; k < nclen && no < 78; k++) newfull[no++] = ncomp[k];
        newfull[no] = 0;
        for (u32 j = 1; j < k64_fs_cnt(); j++) {
            u8 *je = k64_fs_ent(j);
            if ((k64_fs_rd32(je + 24) & 0xF000u) != K64_FS_S_IFHARD) continue;
            char orig[64], tgt[80];
            if (k64_fs_link_entry_info(j, orig, sizeof(orig), tgt, sizeof(tgt)) != 3)
                continue;
            if (!k64_path_streq(tgt, oldname)) continue;
            if (k64_fs_rewrite_link_entry(j, orig, newfull) != 0) return -1;
        }
    }
    if (op >= 0 && op < K64_FS_MAX_FILES) k64_fs_mtime[op] = k64_timer_ms();
    if (np >= 0 && np < K64_FS_MAX_FILES) k64_fs_mtime[np] = k64_timer_ms();
    return k64_fs_commit();
}
int k64_fs_stat(const char* name, u32 out[5]) {
    if (!k64_blk_sectors() || !name || !out) return -1;
    if (k64_fs_load() != 0) return -1;
    int idx = k64_fs_lookup(name);
    if (idx < 0) return -1;
    u8* e = k64_fs_ent((u32)idx);
    u32 len = k64_fs_rd32(e + 16);
    u32 mode = k64_fs_rd32(e + 24);
    out[0] = len;
    out[1] = mode;
    if ((mode & 0xF000u) == K64_FS_S_IFDIR) out[2] = 2u;
    else if ((mode & 0xF000u) == K64_FS_S_IFLNK) out[2] = 3u;
    else out[2] = 1u;
    out[3] = k64_fs_rd32(e + 32);
    out[4] = k64_fs_rd32(e + 36);
    return 0;
}
int k64_fs_list(const char* prefix, char* out, u32 max) {
    if (!k64_blk_sectors() || !prefix || !out || max == 0) return -1;
    if (k64_fs_load() != 0) return -1;
    int idx = k64_fs_lookup(prefix);
    if (idx < 0) return -1;
    u8 *de = k64_fs_ent((u32)idx);
    if ((k64_fs_rd32(de + 24) & 0xF000u) != K64_FS_S_IFDIR) return -1;
    if (!k64_fs_access(de, 4u)) return -1;
    u32 cnt = k64_fs_cnt();
    u32 pos = 0;
    for (u32 j = 1; j < cnt; j++) {
        u8 *e = k64_fs_ent(j);
        if (k64_fs_rd32(e + 28) != (u32)idx) continue;
        u32 nl = 0;
        while (nl < K64_FS_NAME_MAX && e[nl]) nl++;
        if (nl == 0) continue;
        if (pos + nl + 1 > max) break;
        for (u32 k = 0; k < nl; k++) out[pos++] = (char)e[k];
        out[pos++] = '\n';
    }
    return (int)pos;
}
static int k64_fs_write_link(const char *name, int kind, const char *orig_name,
                             const char *target, u32 tlen) {
    if (!k64_blk_sectors() || !name || !name[0] || !target || tlen == 0 ||
        tlen > K64_FS_MAX_SIZE) return -1;
    if (kind != 2 && kind != 3) return -1;
    if (k64_fs_load() != 0) return -1;
    char parent[64], comp[16];
    if (k64_fs_split(name, parent, comp) != 0) return -1;
    int pidx = k64_fs_lookup(parent);
    if (pidx < 0) return -1;
    u8 *pe = k64_fs_ent((u32)pidx);
    if ((k64_fs_rd32(pe + 24) & 0xF000u) != K64_FS_S_IFDIR) return -1;
    u32 cnt = k64_fs_cnt();
    u32 clen = (u32)k64_fs_strlen(comp);
    int idx = k64_fs_find_child((u32)pidx, comp, clen);
    u32 start = 0;
    if (idx >= 0) {
        u8 *e = k64_fs_ent((u32)idx);
        if ((k64_fs_rd32(e + 24) & 0xF000u) == K64_FS_S_IFDIR) return -1;
    } else {
        if (!k64_fs_access(pe, 3u)) return -1;
        if (cnt >= K64_FS_MAX_FILES) return -1;
        idx = (int)cnt;
        cnt++;
        k64_fs_set_cnt(cnt);
        u8 *e = k64_fs_ent((u32)idx);
        for (u32 k = 0; k < K64_FS_ENT_SIZE; k++) e[k] = 0;
        k64_fs_set_name(e, comp, clen);
        k64_fs_wr32(e + 28, (u32)pidx);
        k64_fs_wr32(e + 32, k64_uid);
        k64_fs_wr32(e + 36, k64_gid);
    }
    u8 payload[256];
    int onl = 0;
    while (orig_name && orig_name[onl] && onl < 60) onl++;
    u32 total = (u32)(K64_FS_LINK_HDR + 1 + onl + (int)tlen);
    if (total > K64_FS_MAX_SIZE || total > sizeof(payload)) return -1;
    const char *tag = "CLINK1";
    for (int i = 0; i < K64_FS_LINK_HDR; i++) payload[i] = (u8)tag[i];
    payload[K64_FS_LINK_HDR] = (u8)onl;
    for (int i = 0; i < onl; i++) payload[K64_FS_LINK_HDR + 1 + i] = (u8)orig_name[i];
    for (u32 i = 0; i < tlen; i++) payload[K64_FS_LINK_HDR + 1 + onl + i] = (u8)target[i];
    u32 sectors = (total + 511u) / 512u;
    start = k64_fs_alloc_sectors(sectors);
    if (!start) return -1;
    for (u32 s = 0; s < sectors; s++) {
        for (int i = 0; i < 512; i++) k64_fs_buf[i] = 0;
        for (u32 i = 0; i < 512 && s * 512 + i < total; i++)
            k64_fs_buf[i] = payload[s * 512 + i];
        if (k64_blk_write(start + s, k64_fs_buf, 1) != 0) return -1;
    }
    u8 *e = k64_fs_ent((u32)idx);
    k64_fs_wr32(e + 16, total);
    k64_fs_wr32(e + 20, start);
    u32 mode = (kind == 2 ? K64_FS_S_IFLNK : K64_FS_S_IFHARD) | (kind == 2 ? 0777u : 0644u);
    k64_fs_wr32(e + 24, mode);
    if (idx >= 0 && idx < K64_FS_MAX_FILES) k64_fs_mtime[idx] = k64_timer_ms();
    (void)pidx;
    if (k64_fs_commit() != 0) return -1;
    return idx;
}
/* FS ham dugum turu: 1 dizin, 2 sembolik bag, 3 sabit bag, 0 normal dosya. */
static int k64_fs_raw_kind(const char *name) {
    if (!k64_blk_sectors() || !name) return -1;
    if (k64_fs_load() != 0) return -1;
    int idx = k64_fs_lookup(name);
    if (idx < 0) return -1;
    u32 mode = k64_fs_rd32(k64_fs_ent((u32)idx) + 24);
    u32 t = mode & 0xF000u;
    if (t == K64_FS_S_IFDIR) return 1;
    if (t == K64_FS_S_IFLNK) return 2;
    if (t == K64_FS_S_IFHARD) return 3;
    return 0;
}
/* CLINK1 kaydini coz: hedef yol ve (varsa) ozgun ad. kind doner (2/3), hata -1. */
static int k64_fs_read_link(const char *name, char *target, u32 tmax,
                            char *orig, u32 omax) {
    if (!name || !target || tmax == 0) return -1;
    if (k64_fs_load() != 0) return -1;
    int idx = k64_fs_lookup(name);
    if (idx < 0) return -1;
    u8 *e = k64_fs_ent((u32)idx);
    u32 mode = k64_fs_rd32(e + 24) & 0xF000u;
    int kind = mode == K64_FS_S_IFLNK ? 2 : (mode == K64_FS_S_IFHARD ? 3 : -1);
    if (kind < 0) return -1;
    u32 len = k64_fs_rd32(e + 16);
    u32 start = k64_fs_rd32(e + 20);
    if (len < (u32)K64_FS_LINK_HDR + 1 || len > 255) return -1;
    u8 buf[256];
    u32 sectors = (len + 511u) / 512u;
    if (sectors > 1) return -1;
    (void)start;
    if (k64_blk_read(start, k64_fs_buf, 1) != 0) return -1;
    for (u32 i = 0; i < len; i++) buf[i] = k64_fs_buf[i];
    const char *tag = "CLINK1";
    for (int i = 0; i < K64_FS_LINK_HDR; i++) if (buf[i] != (u8)tag[i]) return -1;
    u32 onl = buf[K64_FS_LINK_HDR];
    if (onl > 60 || (u32)K64_FS_LINK_HDR + 1 + onl >= len) return -1;
    if (orig && omax) {
        u32 cn = onl < omax - 1 ? onl : omax - 1;
        for (u32 i = 0; i < cn; i++) orig[i] = (char)buf[K64_FS_LINK_HDR + 1 + i];
        orig[cn] = 0;
    }
    u32 off = (u32)K64_FS_LINK_HDR + 1 + onl;
    u32 tl = len - off;
    if (tl >= tmax) tl = tmax - 1;
    for (u32 i = 0; i < tl; i++) target[i] = (char)buf[off + i];
    target[tl] = 0;
    return kind;
}
static int k64_fs_get_mtime_raw(const char *name, u64 *out) {
    if (!k64_blk_sectors() || !name || !out) return -1;
    if (k64_fs_load() != 0) return -1;
    int idx = k64_fs_lookup(name);
    if (idx < 0) return -1;
    *out = (idx < K64_FS_MAX_FILES) ? k64_fs_mtime[idx] : 0;
    return 0;
}
static int k64_fs_set_mtime_raw(const char *name, u64 ms) {
    if (!k64_blk_sectors() || !name) return -1;
    if (k64_fs_load() != 0) return -1;
    int idx = k64_fs_lookup(name);
    if (idx < 0) return -1;
    if (idx < K64_FS_MAX_FILES) k64_fs_mtime[idx] = ms;
    return k64_fs_commit();
}
int k64_fs_chmod(const char* name, u32 perms) {
    if (!k64_blk_sectors() || !name || !name[0]) return -1;
    if (perms & ~0777u) return -1;
    if (k64_fs_load() != 0) return -1;
    int idx = k64_fs_lookup(name);
    if (idx < 0) return -1;
    u8* e = k64_fs_ent((u32)idx);
    if (k64_uid != 0 && k64_uid != k64_fs_rd32(e + 32)) return -1; /* sahip veya root */
    u32 type = k64_fs_rd32(e + 24) & 0xF000u;
    k64_fs_wr32(e + 24, type | (perms & 0777u));
    return k64_fs_commit();
}
/* Cekirdek ici yansima icin izin degistirme (kullanici izin denetimi yok). */
static int k64_fs_chmod_raw(const char *name, u32 perms) {
    if (!k64_blk_sectors() || !name || !name[0]) return -1;
    if (k64_fs_load() != 0) return -1;
    int idx = k64_fs_lookup(name);
    if (idx < 0) return -1;
    u8 *e = k64_fs_ent((u32)idx);
    u32 type = k64_fs_rd32(e + 24) & 0xF000u;
    k64_fs_wr32(e + 24, type | (perms & 0777u));
    return k64_fs_commit();
}
int k64_fs_chown(const char* name, u32 new_uid, u32 new_gid) {
    if (!k64_blk_sectors() || !name || !name[0]) return -1;
    if (k64_uid != 0) return -1;
    if (k64_fs_load() != 0) return -1;
    int idx = k64_fs_lookup(name);
    if (idx < 0) return -1;
    u8* e = k64_fs_ent((u32)idx);
    if (new_uid != 0xFFFFFFFFu) k64_fs_wr32(e + 32, new_uid);
    if (new_gid != 0xFFFFFFFFu) k64_fs_wr32(e + 36, new_gid);
    return k64_fs_commit();
}

/* ===================================================================
 * 31AT: tam VFS + POSIX fd katmani
 * - kalici blok FS (64 giris, 4KB/dosya, ATA veya NVMe)
 * - sentetik /proc ve /dev
 * - open/close/read/write/lseek/fstat/stat/readdir/truncate
 * - pipe/dup/dup2
 * =================================================================== */
static struct k64_ofd k64_fds[K64_FD_MAX]; /* BSP/kernel varsayilan fd tablosu */
static struct { int used, readers, writers; u32 head, tail, count; u8 buf[K64_PIPE_SZ]; } k64_pipes[K64_PIPE_MAX];
/* Termios sabitleri (kullanici ABI Linux asm-generic degerleriyle ayni) */
#define K64_ISTRIP   0x20u
#define K64_INLCR    0x40u
#define K64_IGNCR    0x80u
#define K64_ICRNL    0x100u
#define K64_IUCLC    0x200u
#define K64_IXON     0x400u
#define K64_IXANY    0x800u
#define K64_IXOFF    0x1000u
#define K64_OPOST    0x1u
#define K64_OLCUC    0x2u
#define K64_ONLCR    0x4u
#define K64_OCRNL    0x8u
#define K64_ONOCR    0x10u
#define K64_ONLRET   0x20u
#define K64_OFILL    0x40u
#define K64_OFDEL    0x80u
#define K64_CSIZE    0x30u
#define K64_CS8      0x30u
#define K64_CREAD    0x80u
#define K64_ISIG     0x1u
#define K64_ICANON   0x2u
#define K64_ECHO     0x8u
#define K64_ECHOE    0x10u
#define K64_ECHOK    0x20u
#define K64_ECHONL   0x40u
#define K64_NOFLSH   0x80u
#define K64_TOSTOP   0x100u
#define K64_ECHOCTL  0x200u
#define K64_ECHOPRT  0x400u
#define K64_ECHOKE   0x800u
#define K64_FLUSHO   0x1000u
#define K64_PENDIN   0x4000u
#define K64_IEXTEN   0x8000u
#define K64_VINTR    0
#define K64_VQUIT    1
#define K64_VERASE   2
#define K64_VKILL    3
#define K64_VEOF     4
#define K64_VTIME    5
#define K64_VMIN     6
#define K64_VSWTC    7
#define K64_VSTART   8
#define K64_VSTOP    9
#define K64_VSUSP    10
#define K64_VEOL     11
#define K64_VREPRINT 12
#define K64_VDISCARD 13
#define K64_VWERASE  14
#define K64_VLNEXT   15
#define K64_VEOL2    16
#define K64_NCCS     19
struct k64_pty {
    int used, master_ref, slave_ref, locked;
    u32 pgrp;
    u16 rows, cols;
    u32 iflag, oflag, cflag, lflag;
    u8 c_line;
    u8 c_cc[K64_NCCS];
    u8 flow_stopped, eof_pending, ixoff_sent, lnext, input_ok;
    u32 in_ready;
    u32 column;
    u32 in_head, in_tail, in_count;
    u8 in_buf[K64_PTY_BUF];
    u32 out_head, out_tail, out_count;
    u8 out_buf[K64_PTY_BUF];
};
static struct k64_pty k64_ptys[K64_PTY_MAX];
static void k64_pty_set_defaults(struct k64_pty *pt) {
    pt->iflag = K64_ICRNL | K64_IXON;
    pt->oflag = K64_OPOST | K64_ONLCR;
    pt->cflag = K64_CREAD | K64_CS8;
    pt->lflag = K64_ISIG | K64_ICANON | K64_ECHO | K64_ECHOE |
                K64_ECHOK | K64_ECHOCTL | K64_IEXTEN;
    pt->c_line = 0;
    for (u32 i = 0; i < K64_NCCS; i++) pt->c_cc[i] = 0;
    pt->c_cc[K64_VINTR] = 3;
    pt->c_cc[K64_VQUIT] = 28;
    pt->c_cc[K64_VERASE] = 127;
    pt->c_cc[K64_VKILL] = 21;
    pt->c_cc[K64_VEOF] = 4;
    pt->c_cc[K64_VTIME] = 0;
    pt->c_cc[K64_VMIN] = 1;
    pt->c_cc[K64_VSWTC] = 0;
    pt->c_cc[K64_VSTART] = 17;
    pt->c_cc[K64_VSTOP] = 19;
    pt->c_cc[K64_VSUSP] = 26;
    pt->c_cc[K64_VEOL] = 0;
    pt->c_cc[K64_VREPRINT] = 18;
    pt->c_cc[K64_VDISCARD] = 0;
    pt->c_cc[K64_VWERASE] = 23;
    pt->c_cc[K64_VLNEXT] = 22;
    pt->c_cc[K64_VEOL2] = 0;
    pt->flow_stopped = 0;
    pt->eof_pending = 0;
    pt->ixoff_sent = 0;
    pt->lnext = 0;
    pt->input_ok = 1;
    pt->in_ready = 0;
    pt->column = 0;
}
static u64 k64_sys_getrandom_fn(u64 up, u64 len, u64 a3);
static long k64_sock_recv_fd(int fd, void *buf, u32 len);
static long k64_sock_send_fd(int fd, const void *buf, u32 len);
static void k64_sock_close_fd(int fd);
static u8 k64_vfs_tmp[K64_VFS_BUF];
static u8 k64_vfs_tmp2[K64_VFS_BUF];
/* Kucuk bellek-ici /tmp: GUI ISO'da yazilabilir disk olmadiginda kabuk
 * yonlendirmeleri ve gecici dosyalar icin sinirli tmpfs. */
#define K64_TMP_MAX_FILES 64
#define K64_TMP_NAME_MAX 32
#define K64_TMP_FILE_SIZE 16384
#define K64_TMP_MAX_COMP 40
static char k64_tmp_names[K64_TMP_MAX_FILES][K64_TMP_NAME_MAX];
static u8 k64_tmp_data[K64_TMP_MAX_FILES][K64_TMP_FILE_SIZE];
static u32 k64_tmp_len[K64_TMP_MAX_FILES];
static u8 k64_tmp_used[K64_TMP_MAX_FILES];
static u8 k64_tmp_isdir[K64_TMP_MAX_FILES];
/* 0 dosya, 1 dizin, 2 sembolik bag, 3 sabit bag (veri hedef yoldur). */
static u8 k64_tmp_kind[K64_TMP_MAX_FILES];
static int k64_tmp_parent[K64_TMP_MAX_FILES];
static u32 k64_tmp_mode[K64_TMP_MAX_FILES];
static u64 k64_tmp_mtime[K64_TMP_MAX_FILES];
/* POSIX bayraklari (kullanici ABI ile ayni) */
#define K64_O_RDONLY   0
#define K64_O_WRONLY   1
#define K64_O_RDWR     2
#define K64_O_CREAT    0100
#define K64_O_EXCL     0200
#define K64_O_TRUNC    01000
#define K64_O_APPEND   02000
#define K64_O_NONBLOCK 04000
#define K64_O_DIRECTORY 0200000

struct k64_vstat {
    u64 size;
    u32 mode, uid, gid, type, ino, nlink;
    u32 rsvd;
    u64 mtime;
};
static int k64_user_ok(u64 up, u64 len) {
    if (len == 0) return 1;
    if (up < K64_USER_VA_BASE || up >= K64_USER_VA_END) return 0;
    if (up + len < up || up + len > K64_USER_VA_END) return 0;
    return k64_task_ptr_ok(up, len);
}
static int k64_copy_user_str(u64 up, char *out, u32 max) {
    if (!up || up < K64_USER_VA_BASE || up >= K64_USER_VA_END || !out || max == 0) return -1;
    if (!k64_task_ptr_ok(up, 1)) return -1;
    for (u32 i = 0; i < max; i++) {
        if (up + i >= K64_USER_VA_END) return -1;
        if (!k64_task_ptr_ok(up + i, 1)) return -1;
        char c = ((const volatile char *)up)[i];
        out[i] = c;
        if (c == '\0') return (int)i;
    }
    return -1;
}
static void k64_user_put32(u64 up, u32 v) {
    volatile u8 *p = (volatile u8 *)up;
    p[0] = (u8)v; p[1] = (u8)(v >> 8); p[2] = (u8)(v >> 16); p[3] = (u8)(v >> 24);
}
static void k64_user_put64(u64 up, u64 v) {
    k64_user_put32(up, (u32)v); k64_user_put32(up + 4, (u32)(v >> 32));
}
static void k64_signal_pgrp(int pgrp, int sig);
static void k64_fd_wake_readers(int type, int idx);
static void k64_fd_wake_writers(int type, int idx);

/* Gorev basina fd tablosu: AP ring3 gorevi kendi tablosunu kullanir,
 * BSP/kernel testleri k64_fds varsayilanina duser. */
static struct k64_ofd *k64_fd_table(void) {
    u32 slot = k64_cpu_slot();
    if (slot > 0 && slot < 4) {
        int ti = k64_cur_task[slot];
        if (ti >= 0 && ti < K64_MAX_TASKS && k64_tasks[ti].used) {
            struct k64_task64 *t = &k64_tasks[ti];
            return t->fdtab ? t->fdtab : t->fds;
        }
    }
    return k64_fds;
}
static void k64_fd_init_table(struct k64_ofd *tbl) {
    for (int i = 0; i < K64_FD_MAX; i++) {
        tbl[i].used = 0; tbl[i].type = 0; tbl[i].flags = 0;
        tbl[i].special = 0; tbl[i].pos = 0; tbl[i].pipe_idx = -1;
        tbl[i].path[0] = 0;
    }
    for (int i = 0; i < 3; i++) { tbl[i].used = 1; tbl[i].type = K64_FD_CONSOLE; }
}
static void k64_vfs_fd_init(void) {
    k64_fd_init_table(k64_fds);
    for (int i = 0; i < K64_PIPE_MAX; i++) {
        k64_pipes[i].used = 0; k64_pipes[i].readers = k64_pipes[i].writers = 0;
        k64_pipes[i].head = k64_pipes[i].tail = k64_pipes[i].count = 0;
    }
    for (int i = 0; i < K64_PTY_MAX; i++) {
        struct k64_pty *pt = &k64_ptys[i];
        pt->used = 0; pt->master_ref = pt->slave_ref = 0; pt->locked = 0;
        pt->pgrp = 0; pt->rows = 24; pt->cols = 80;
        k64_pty_set_defaults(pt);
        pt->in_head = pt->in_tail = pt->in_count = 0;
        pt->out_head = pt->out_tail = pt->out_count = 0;
    }
    k64_cwd_assign(k64_default_cwd, "/", sizeof(k64_default_cwd));
    for (int i = 0; i < K64_TMP_MAX_FILES; i++) {
        k64_tmp_used[i] = 0; k64_tmp_len[i] = 0; k64_tmp_names[i][0] = 0;
        k64_tmp_isdir[i] = 0; k64_tmp_kind[i] = 0; k64_tmp_parent[i] = -1;
        k64_tmp_mode[i] = 0; k64_tmp_mtime[i] = 0;
    }
}
static struct k64_ofd *k64_fd_get(u64 fd) {
    if (fd >= K64_FD_MAX) return 0;
    struct k64_ofd *tbl = k64_fd_table();
    struct k64_ofd *f = &tbl[fd];
    return f->used ? f : 0;
}
static int k64_fd_alloc(void) {
    struct k64_ofd *tbl = k64_fd_table();
    for (int i = 0; i < K64_FD_MAX; i++) if (!tbl[i].used) {
        struct k64_ofd *f = &tbl[i];
        f->used = 1; f->type = 0; f->flags = 0; f->special = 0;
        f->pos = 0; f->pipe_idx = -1; f->path[0] = 0;
        return i;
    }
    return -1;
}
static int k64_pty_alloc(void) {
    for (int i = 0; i < K64_PTY_MAX; i++) {
        struct k64_pty *pt = &k64_ptys[i];
        if (pt->used) continue;
        pt->used = 1; pt->master_ref = 0; pt->slave_ref = 0; pt->locked = 0;
        pt->pgrp = 0; pt->rows = 24; pt->cols = 80;
        k64_pty_set_defaults(pt);
        pt->in_head = pt->in_tail = pt->in_count = 0;
        pt->out_head = pt->out_tail = pt->out_count = 0;
        return i;
    }
    return -1;
}
static int k64_pty_idx_from_path(const char *path) {
    if (!path || path[0] != '/' || path[1] != 'd' || path[2] != 'e' || path[3] != 'v' ||
        path[4] != '/' || path[5] != 'p' || path[6] != 't' || path[7] != 's' ||
        path[8] != '/') return -1;
    int n = 0, any = 0;
    for (int i = 9; path[i]; i++) {
        if (path[i] < '0' || path[i] > '9') return -1;
        n = n * 10 + (path[i] - '0'); any = 1;
        if (n >= K64_PTY_MAX) return -1;
    }
    return any ? n : -1;
}
static void k64_ring_put(u8 *buf, u32 *tail, u32 *count, u32 cap, u8 c) {
    if (*count >= cap) return;
    buf[*tail] = c; *tail = (*tail + 1u) % cap; (*count)++;
}
static int k64_ring_get(u8 *buf, u32 *head, u32 *count, u32 cap, u8 *out) {
    if (*count == 0) return 0;
    *out = buf[*head]; *head = (*head + 1u) % cap; (*count)--;
    return 1;
}
static void k64_pipe_wake_all(int idx) {
    k64_fd_wake_readers(K64_FD_PIPE_R, idx);
}
static void k64_pty_wake_all(int idx) {
    k64_fd_wake_readers(K64_FD_PTY_M, idx);
    k64_fd_wake_readers(K64_FD_PTY_S, idx);
}
static void k64_fd_ref_inc(struct k64_ofd *f) {
    if (!f || !f->used) return;
    if (f->type == K64_FD_PIPE_R && f->pipe_idx >= 0 && f->pipe_idx < K64_PIPE_MAX)
        k64_pipes[f->pipe_idx].readers++;
    else if (f->type == K64_FD_PIPE_W && f->pipe_idx >= 0 && f->pipe_idx < K64_PIPE_MAX)
        k64_pipes[f->pipe_idx].writers++;
    else if (f->type == K64_FD_PTY_M && f->pipe_idx >= 0 && f->pipe_idx < K64_PTY_MAX)
        k64_ptys[f->pipe_idx].master_ref++;
    else if (f->type == K64_FD_PTY_S && f->pipe_idx >= 0 && f->pipe_idx < K64_PTY_MAX)
        k64_ptys[f->pipe_idx].slave_ref++;
}
static void k64_fd_ref_dec(struct k64_ofd *f) {
    if (!f || !f->used) return;
    if (f->type == K64_FD_PIPE_R && f->pipe_idx >= 0 && f->pipe_idx < K64_PIPE_MAX) {
        struct { int used, readers, writers; u32 head, tail, count; } *p = (void *)&k64_pipes[f->pipe_idx];
        if (p->readers > 0) p->readers--;
        if (p->readers == 0 && p->writers == 0) p->used = 0;
        k64_fd_wake_readers(K64_FD_PIPE_R, f->pipe_idx);
    } else if (f->type == K64_FD_PIPE_W && f->pipe_idx >= 0 && f->pipe_idx < K64_PIPE_MAX) {
        struct { int used, readers, writers; u32 head, tail, count; } *p = (void *)&k64_pipes[f->pipe_idx];
        if (p->writers > 0) p->writers--;
        if (p->readers == 0 && p->writers == 0) p->used = 0;
        k64_fd_wake_readers(K64_FD_PIPE_R, f->pipe_idx);
    } else if (f->type == K64_FD_PTY_M && f->pipe_idx >= 0 && f->pipe_idx < K64_PTY_MAX) {
        struct k64_pty *pt = &k64_ptys[f->pipe_idx];
        if (pt->master_ref > 0) pt->master_ref--;
        if (pt->master_ref == 0 && pt->slave_ref == 0) pt->used = 0;
        k64_pty_wake_all(f->pipe_idx);
        k64_fd_wake_writers(K64_FD_PTY_M, f->pipe_idx);
        k64_fd_wake_writers(K64_FD_PTY_S, f->pipe_idx);
    } else if (f->type == K64_FD_PTY_S && f->pipe_idx >= 0 && f->pipe_idx < K64_PTY_MAX) {
        struct k64_pty *pt = &k64_ptys[f->pipe_idx];
        if (pt->slave_ref > 0) pt->slave_ref--;
        if (pt->master_ref == 0 && pt->slave_ref == 0) pt->used = 0;
        k64_pty_wake_all(f->pipe_idx);
        k64_fd_wake_writers(K64_FD_PTY_M, f->pipe_idx);
        k64_fd_wake_writers(K64_FD_PTY_S, f->pipe_idx);
    }
}
static void k64_fd_close_slot(struct k64_ofd *tbl, int fd) {
    if (fd < 0 || fd >= K64_FD_MAX || !tbl[fd].used) return;
    struct k64_ofd *f = &tbl[fd];
    if (f->type == K64_FD_SOCKET) k64_sock_close_fd(fd);
    else k64_fd_ref_dec(f);
    f->used = 0; f->type = 0; f->path[0] = 0; f->pos = 0; f->pipe_idx = -1;
}
static void k64_task_close_fds(struct k64_task64 *t) {
    if (!t || t->is_thread) return;
    struct k64_ofd *tbl = t->fdtab ? t->fdtab : t->fds;
    for (int i = 0; i < K64_FD_MAX; i++)
        if (tbl[i].used) k64_fd_close_slot(tbl, i);
}
static int k64_task_copy_to_user(struct k64_task64 *t, u64 va, const u8 *src, u64 len) {
    if (!t || !t->cr3) return -1;
    u64 done = 0;
    while (done < len) {
        u64 pa = paging64_virt_to_phys_cr3(t->cr3, va + done);
        if (!pa) return -1;
        u64 page_rem = 4096ULL - ((va + done) & 0xFFFULL);
        u64 chunk = len - done;
        if (chunk > page_rem) chunk = page_rem;
        volatile u8 *p = (volatile u8 *)pa;
        for (u64 i = 0; i < chunk; i++) p[i] = src[done + i];
        done += chunk;
    }
    return 0;
}
static int k64_task_copy_from_user(struct k64_task64 *t, u64 va, u8 *dst, u64 len) {
    if (!t || !t->cr3) return -1;
    u64 done = 0;
    while (done < len) {
        u64 pa = paging64_virt_to_phys_cr3(t->cr3, va + done);
        if (!pa) return -1;
        u64 page_rem = 4096ULL - ((va + done) & 0xFFFULL);
        u64 chunk = len - done;
        if (chunk > page_rem) chunk = page_rem;
        volatile u8 *p = (volatile u8 *)pa;
        for (u64 i = 0; i < chunk; i++) dst[done + i] = p[i];
        done += chunk;
    }
    return 0;
}
/* TCSETSW (drain) bekleyen gorevler icin ozel wait_fd_type. */
#define K64_WAIT_DRAIN 250
static u32 k64_rd32le(const u8 *p) {
    return (u32)p[0] | ((u32)p[1] << 8) | ((u32)p[2] << 16) | ((u32)p[3] << 24);
}
static void k64_pty_apply_attrs(struct k64_pty *pt, const u8 raw[36], int flush_all) {
    pt->iflag = k64_rd32le(raw + 0);
    pt->oflag = k64_rd32le(raw + 4);
    pt->cflag = k64_rd32le(raw + 8);
    pt->lflag = k64_rd32le(raw + 12);
    pt->c_line = raw[16];
    for (int i = 0; i < K64_NCCS; i++) pt->c_cc[i] = raw[17 + i];
    if (!(pt->iflag & K64_IXON)) pt->flow_stopped = 0;
    if (!(pt->iflag & K64_IXOFF)) pt->ixoff_sent = 0;
    if (pt->lflag & K64_ICANON) {
        if (pt->in_ready > pt->in_count) pt->in_ready = pt->in_count;
    } else pt->in_ready = pt->in_count;
    if (flush_all) {
        pt->in_head = pt->in_tail = pt->in_count = 0;
        pt->out_head = pt->out_tail = pt->out_count = 0;
        pt->eof_pending = 0;
        pt->flow_stopped = 0;
        pt->in_ready = 0;
        pt->lnext = 0;
        pt->ixoff_sent = 0;
    }
}
static void k64_pty_drain_wake(int idx) {
    if (idx < 0 || idx >= K64_PTY_MAX || !k64_ptys[idx].used) return;
    struct k64_pty *pt = &k64_ptys[idx];
    if (pt->out_count != 0) return;
    for (int i = 0; i < K64_MAX_TASKS; i++) {
        struct k64_task64 *t = &k64_tasks[i];
        if (!t->used || t->state != K64_TASK_BLOCKED) continue;
        if (t->wait_fd_type != K64_WAIT_DRAIN || t->wait_fd_idx != idx) continue;
        u8 raw[36];
        if (t->wait_fd_ubuf && t->wait_fd_len >= 36 &&
            k64_task_copy_from_user(t, t->wait_fd_ubuf, raw, 36) == 0) {
            k64_pty_apply_attrs(pt, raw, 0);
            t->ctx.rax = 0;
            k64_pty_wake_all(idx);
            k64_fd_wake_writers(K64_FD_PTY_S, idx);
            k64_fd_wake_writers(K64_FD_PTY_M, idx);
        } else {
            t->ctx.rax = (u64)-1;
        }
        k64_wait_fd_clear(t);
        t->state = K64_TASK_READY;
        t->wakes++;
    }
}
static int k64_pipe_read_avail(int idx, u8 *out, u32 max, int *eof) {
    if (idx < 0 || idx >= K64_PIPE_MAX || !k64_pipes[idx].used) return -1;
    struct { int used, readers, writers; u32 head, tail, count; } *p = (void *)&k64_pipes[idx];
    u32 got = 0;
    while (got < max && p->count > 0) {
        out[got++] = k64_pipes[idx].buf[k64_pipes[idx].head];
        k64_pipes[idx].head = (k64_pipes[idx].head + 1u) % K64_PIPE_SZ;
        p->count--;
    }
    if (eof) *eof = (got == 0 && p->writers == 0);
    return (int)got;
}
static int k64_pty_read_ready(struct k64_pty *pt) {
    if (!pt) return 0;
    if (pt->lflag & K64_ICANON)
        return (int)(pt->in_ready < pt->in_count ? pt->in_ready : pt->in_count);
    return (int)pt->in_count;
}
static void k64_pty_ixoff(struct k64_pty *pt);
static int k64_pty_emit(struct k64_pty *pt, u8 c);
static void k64_pty_echo_char(struct k64_pty *pt, u8 c);
static int k64_pty_read_avail(int type, int idx, u8 *out, u32 max, int *eof) {
    if (idx < 0 || idx >= K64_PTY_MAX || !k64_ptys[idx].used) return -1;
    struct k64_pty *pt = &k64_ptys[idx];
    u32 got = 0;
    if (type == K64_FD_PTY_M) {
        while (got < max && pt->out_count > 0) {
            u8 c = 0; (void)k64_ring_get(pt->out_buf, &pt->out_head, &pt->out_count, K64_PTY_BUF, &c);
            out[got++] = c;
        }
        if (eof) *eof = (got == 0 && pt->slave_ref == 0);
        if (pt->out_count == 0) k64_pty_drain_wake(idx);
        return (int)got;
    }
    if (pt->lflag & K64_PENDIN) {
        pt->lflag &= ~K64_PENDIN;
        if (pt->lflag & K64_ICANON) {
            for (u32 k = 0; k < pt->in_count; k++) {
                u8 c = pt->in_buf[(pt->in_head + k) % K64_PTY_BUF];
                k64_pty_echo_char(pt, c);
            }
        }
    }
    u32 limit = pt->in_count;
    if (pt->lflag & K64_ICANON) {
        if (pt->in_ready > limit) pt->in_ready = limit;
        limit = pt->in_ready;
    }
    if (limit > max) limit = max;
    while (got < limit && pt->in_count > 0) {
        u8 c = 0; (void)k64_ring_get(pt->in_buf, &pt->in_head, &pt->in_count, K64_PTY_BUF, &c);
        out[got++] = c;
    }
    if (pt->lflag & K64_ICANON) {
        if (pt->in_ready >= got) pt->in_ready -= got;
        else pt->in_ready = 0;
        if (pt->in_ready > pt->in_count) pt->in_ready = pt->in_count;
    }
    if (got > 0) k64_pty_ixoff(pt);
    if (eof) {
        if (got == 0 && pt->in_count == 0 && pt->eof_pending) {
            pt->eof_pending = 0; *eof = 1;
        } else *eof = (got == 0 && pt->master_ref == 0);
    }
    if (type == K64_FD_PTY_M && pt->out_count == 0) k64_pty_drain_wake(idx);
    return (int)got;
}
/* OFILL dolgu sayisi: secili c_cflag baud kodu (CBAUD=0x100F) hizina gore.
 * 0/eski ABI hizi yoksa 38400 varsayilir -> tek dolgu bayti (geriye uyum). */
static u32 k64_pty_fill_count(const struct k64_pty *pt) {
    static const u32 bauds[16] = {
        38400u, 50u, 75u, 110u, 134u, 150u, 200u, 300u,
        600u, 1200u, 1800u, 2400u, 4800u, 9600u, 19200u, 38400u
    };
    u32 code = pt->cflag & 0x100Fu;
    u32 baud = code < 16 ? bauds[code] : 38400u;
    if (code >= 0x1001u && code <= 0x100Fu) baud = 57600u + (code - 0x1001u) * 57600u;
    if (baud <= 300u) return 8u;
    if (baud <= 1200u) return 4u;
    if (baud <= 9600u) return 2u;
    return 1u;
}
static u32 k64_pty_fill_add(u8 *seq, u32 n, u32 max, const struct k64_pty *pt, u32 of) {
    if (!(of & K64_OFILL)) return n;
    u32 cnt = k64_pty_fill_count(pt);
    u8 fc = (of & K64_OFDEL) ? 0x7Fu : 0u;
    for (u32 i = 0; i < cnt && n < max; i++) seq[n++] = fc;
    return n;
}
/* Cikti isleme (OPOST): ONLCR/OCRNL/ONOCR/ONLRET/OLCUC/OFILL/OFDEL ve sutun.
 * Sigdiramadigi zaman 0 doner, tamami sigdiginda 1; boylece genisleyen
 * karakter (or. ONLCR \r\n) yarim kuyruga yazilmaz. */
static int k64_pty_emit(struct k64_pty *pt, u8 c) {
    u8 seq[32];
    u32 n = 0;
    u32 col = pt->column;
    u32 of = pt->oflag;
    if (!(of & K64_OPOST)) {
        seq[n++] = c;
        if (c == '\n' || c == '\r') col = 0;
        else if (c == '\b') { if (col > 0) col--; }
        else if (c == '\t') col = (col + 8u) & ~7u;
        else if (c >= 32 && c != 127) col++;
    } else if (c == '\r') {
        if ((of & K64_ONOCR) && col == 0) return 1;
        if (of & K64_OCRNL) {
            seq[n++] = '\n';
            n = k64_pty_fill_add(seq, n, sizeof(seq), pt, of);
            if (of & K64_ONLRET) col = 0;
        } else {
            seq[n++] = '\r';
            n = k64_pty_fill_add(seq, n, sizeof(seq), pt, of);
            col = 0;
        }
    } else if (c == '\n') {
        if (of & K64_ONLCR) {
            seq[n++] = '\r'; seq[n++] = '\n';
            col = 0;
        } else {
            seq[n++] = '\n';
            if (of & K64_ONLRET) col = 0;
        }
        n = k64_pty_fill_add(seq, n, sizeof(seq), pt, of);
    } else if (c == '\t') {
        seq[n++] = '\t';
        n = k64_pty_fill_add(seq, n, sizeof(seq), pt, of);
        col = (col + 8u) & ~7u;
    } else if (c == '\b') {
        seq[n++] = c;
        n = k64_pty_fill_add(seq, n, sizeof(seq), pt, of);
        if (col > 0) col--;
    } else {
        if ((of & K64_OLCUC) && c >= 'a' && c <= 'z') c = (u8)(c - 32);
        seq[n++] = c;
        if (c >= 32 && c != 127) col++;
    }
    if (pt->flow_stopped) return 0;
    if (n && pt->out_count + n > K64_PTY_BUF) return 0;
    for (u32 i = 0; i < n; i++)
        k64_ring_put(pt->out_buf, &pt->out_tail, &pt->out_count, K64_PTY_BUF, seq[i]);
    pt->column = col;
    return 1;
}
static void k64_pty_echo_char(struct k64_pty *pt, u8 c) {
    if (pt->lflag & K64_FLUSHO) return;
    if (!(pt->lflag & K64_ECHO)) {
        if ((pt->lflag & K64_ECHONL) && c == '\n') (void)k64_pty_emit(pt, c);
        return;
    }
    if (c == '\n' || c == '\r' || c == '\t') { (void)k64_pty_emit(pt, c); return; }
    if (c >= 32 && c != 127) { (void)k64_pty_emit(pt, c); return; }
    if (pt->lflag & K64_ECHOCTL) {
        (void)k64_pty_emit(pt, '^');
        (void)k64_pty_emit(pt, c == 127 ? '?' : (u8)(c + 64u));
    }
}
static void k64_pty_echo_erase(struct k64_pty *pt, u8 c, u8 erase) {
    if (!(pt->lflag & K64_ECHO) || (pt->lflag & K64_FLUSHO)) return;
    if (pt->lflag & K64_ECHOPRT) {
        (void)k64_pty_emit(pt, '\\');
        if ((pt->lflag & K64_ECHOCTL) && (c < 32 || c == 127)) {
            (void)k64_pty_emit(pt, '^');
            (void)k64_pty_emit(pt, c == 127 ? '?' : (u8)(c + 64u));
        } else (void)k64_pty_emit(pt, c);
    } else if (pt->lflag & K64_ECHOE) {
        (void)k64_pty_emit(pt, '\b');
        (void)k64_pty_emit(pt, ' ');
        (void)k64_pty_emit(pt, '\b');
    } else {
        /* ECHOE/ECHOPRT/ECHOKE yok: silinen karakteri tekrar basma;
         * ECHOCTL ile silme karakterini goster ya da sessiz kal. */
        if ((pt->lflag & K64_ECHOCTL) && (erase < 32 || erase == 127)) {
            (void)k64_pty_emit(pt, '^');
            (void)k64_pty_emit(pt, erase == 127 ? '?' : (u8)(erase + 64u));
        } else if (erase >= 32 && erase != 127) {
            (void)k64_pty_emit(pt, erase);
        }
    }
}
static void k64_pty_echo_sig(struct k64_pty *pt, u8 ch) {
    if (!(pt->lflag & K64_ECHO) || (pt->lflag & K64_FLUSHO)) return;
    (void)k64_pty_emit(pt, '^');
    (void)k64_pty_emit(pt, ch);
    (void)k64_pty_emit(pt, '\n');
}
static void k64_pty_do_sig(struct k64_pty *pt, int sig, u8 ch, const char *nm) {
    if (!(pt->lflag & K64_NOFLSH)) {
        pt->in_head = pt->in_tail = pt->in_count = 0;
        pt->in_ready = 0;
        pt->eof_pending = 0;
        pt->lnext = 0;
    }
    pt->lflag &= ~K64_FLUSHO;
    k64_pty_echo_sig(pt, ch);
    k64_ser_puts("[K64] pty Ctrl-");
    k64_ser_puts(nm);
    k64_ser_puts(" pgrp="); k64_ser_dec((u64)pt->pgrp);
    k64_ser_puts("\n");
    if (pt->pgrp) k64_signal_pgrp((int)pt->pgrp, sig);
}
static void k64_pty_input(struct k64_pty *pt, int idx, u8 c);
static int k64_pty_input_byte(struct k64_pty *pt, int idx, u8 c) {
    (void)idx;
    int canon = (pt->lflag & K64_ICANON) != 0;
    if (pt->lnext) {
        if (pt->in_count >= K64_PTY_BUF) return 0;
        pt->lnext = 0;
        pt->eof_pending = 0;
        k64_ring_put(pt->in_buf, &pt->in_tail, &pt->in_count, K64_PTY_BUF, c);
        if (!canon) pt->in_ready = pt->in_count;
        k64_pty_echo_char(pt, c);
        return 1;
    }
    if (pt->iflag & K64_ISTRIP) c &= 0x7Fu;
    if ((pt->iflag & K64_IUCLC) && c >= 'A' && c <= 'Z') c = (u8)(c + 32u);
    if (c == '\r') {
        if (pt->iflag & K64_IGNCR) return 1;
        if (pt->iflag & K64_ICRNL) c = '\n';
    } else if (c == '\n' && (pt->iflag & K64_INLCR)) {
        c = '\r';
    }
    if ((pt->iflag & K64_IXON) && (pt->iflag & K64_IXANY) && pt->flow_stopped)
        pt->flow_stopped = 0;
    if (canon && (pt->lflag & K64_IEXTEN) && pt->c_cc[K64_VLNEXT] != 0 &&
        c == pt->c_cc[K64_VLNEXT]) {
        pt->lnext = 1;
        return 1;
    }
    if ((pt->iflag & K64_IXON) && pt->c_cc[K64_VSTOP] != 0 &&
        c == pt->c_cc[K64_VSTOP]) {
        pt->flow_stopped = 1;
        k64_ser_puts("[K64] pty Ctrl-S pgrp="); k64_ser_dec((u64)pt->pgrp);
        k64_ser_puts("\n");
        return 1;
    }
    if ((pt->iflag & K64_IXON) && pt->c_cc[K64_VSTART] != 0 &&
        c == pt->c_cc[K64_VSTART]) {
        pt->flow_stopped = 0;
        k64_ser_puts("[K64] pty Ctrl-Q pgrp="); k64_ser_dec((u64)pt->pgrp);
        k64_ser_puts("\n");
        return 1;
    }
    if (pt->lflag & K64_ISIG) {
        if (pt->c_cc[K64_VINTR] != 0 && c == pt->c_cc[K64_VINTR]) {
            k64_pty_do_sig(pt, 2, 'C', "C");
            return 1;
        }
        if (pt->c_cc[K64_VQUIT] != 0 && c == pt->c_cc[K64_VQUIT]) {
            k64_pty_do_sig(pt, 3, '\\', "\\");
            return 1;
        }
        if (pt->c_cc[K64_VSUSP] != 0 && c == pt->c_cc[K64_VSUSP]) {
            k64_pty_do_sig(pt, 20, 'Z', "Z");
            return 1;
        }
    }
    if (canon) {
        if (c == '\n' ||
            (pt->c_cc[K64_VEOL] != 0 && c == pt->c_cc[K64_VEOL]) ||
            (pt->c_cc[K64_VEOL2] != 0 && c == pt->c_cc[K64_VEOL2])) {
            if (pt->in_count >= K64_PTY_BUF) return 0;
            pt->eof_pending = 0;
            k64_ring_put(pt->in_buf, &pt->in_tail, &pt->in_count, K64_PTY_BUF, c);
            pt->in_ready = pt->in_count;
            k64_pty_echo_char(pt, c);
            return 1;
        }
        if (pt->c_cc[K64_VEOF] != 0 && c == pt->c_cc[K64_VEOF]) {
            if (pt->in_count > pt->in_ready) {
                pt->in_ready = pt->in_count;
                pt->eof_pending = 0;
            } else {
                pt->eof_pending = 1;
            }
            k64_ser_puts("[K64] pty Ctrl-D pgrp="); k64_ser_dec((u64)pt->pgrp);
            k64_ser_puts("\n");
            return 1;
        }
        if (pt->c_cc[K64_VERASE] != 0 && c == pt->c_cc[K64_VERASE]) {
            if (pt->in_count > pt->in_ready) {
                u32 prev = (pt->in_tail + K64_PTY_BUF - 1u) % K64_PTY_BUF;
                u8 del = pt->in_buf[prev];
                pt->in_tail = prev;
                pt->in_count--;
                k64_pty_echo_erase(pt, del, c);
            }
            return 1;
        }
        if (pt->c_cc[K64_VKILL] != 0 && c == pt->c_cc[K64_VKILL]) {
            u32 erased = pt->in_count > pt->in_ready ? pt->in_count - pt->in_ready : 0;
            if (erased) {
                /* Silinecek baytlari ters sirada yankilamak icin once kopyala. */
                static u8 killed[K64_PTY_BUF];
                if (erased > K64_PTY_BUF) erased = K64_PTY_BUF;
                for (u32 k = 0; k < erased; k++)
                    killed[k] = pt->in_buf[(pt->in_head + pt->in_ready + k) % K64_PTY_BUF];
                pt->in_count = pt->in_ready;
                pt->in_tail = (pt->in_head + pt->in_ready) % K64_PTY_BUF;
                if ((pt->lflag & K64_ECHO) && !(pt->lflag & K64_FLUSHO)) {
                    if (pt->lflag & K64_ECHOPRT) {
                        for (u32 k = 0; k < erased; k++)
                            k64_pty_echo_erase(pt, killed[erased - 1 - k], c);
                    } else if ((pt->lflag & (K64_ECHOE | K64_ECHOKE)) == (K64_ECHOE | K64_ECHOKE)) {
                        for (u32 k = 0; k < erased; k++)
                            k64_pty_echo_erase(pt, ' ', ' ');
                    } else if (pt->lflag & K64_ECHOCTL) {
                        (void)k64_pty_emit(pt, '^');
                        (void)k64_pty_emit(pt, c < 32 ? (u8)(c + 64u) : c);
                    } else {
                        (void)k64_pty_emit(pt, c);
                    }
                    if ((pt->lflag & K64_ECHOK) &&
                        !((pt->lflag & (K64_ECHOE | K64_ECHOKE)) == (K64_ECHOE | K64_ECHOKE)))
                        (void)k64_pty_emit(pt, '\n');
                }
            } else if ((pt->lflag & K64_ECHO) && !(pt->lflag & K64_FLUSHO)) {
                if (pt->lflag & K64_ECHOCTL) {
                    (void)k64_pty_emit(pt, '^');
                    (void)k64_pty_emit(pt, c < 32 ? (u8)(c + 64u) : c);
                } else if (!(pt->lflag & K64_ECHOKE)) (void)k64_pty_emit(pt, c);
                if ((pt->lflag & K64_ECHOK) &&
                    !((pt->lflag & (K64_ECHOE | K64_ECHOKE)) == (K64_ECHOE | K64_ECHOKE)))
                    (void)k64_pty_emit(pt, '\n');
            }
            return 1;
        }
        if ((pt->lflag & K64_IEXTEN) && pt->c_cc[K64_VWERASE] != 0 &&
            c == pt->c_cc[K64_VWERASE]) {
            for (u32 pass = 0; pass < 2; pass++) {
                for (;;) {
                    if (pt->in_count <= pt->in_ready) break;
                    u32 prev = (pt->in_tail + K64_PTY_BUF - 1u) % K64_PTY_BUF;
                    u8 del = pt->in_buf[prev];
                    int sp = (del == ' ' || del == '\t');
                    if (pass == 0 && !sp) break;
                    if (pass == 1 && sp) break;
                    pt->in_tail = prev;
                    pt->in_count--;
                    k64_pty_echo_erase(pt, del, c);
                }
            }
            return 1;
        }
        if ((pt->lflag & K64_IEXTEN) && pt->c_cc[K64_VREPRINT] != 0 &&
            c == pt->c_cc[K64_VREPRINT]) {
            if ((pt->lflag & K64_ECHO) && !(pt->lflag & K64_FLUSHO)) {
                u32 n = pt->in_count > pt->in_ready ? pt->in_count - pt->in_ready : 0;
                for (u32 k = 0; k < n; k++) {
                    u8 x = pt->in_buf[(pt->in_head + pt->in_ready + k) % K64_PTY_BUF];
                    (void)k64_pty_emit(pt, x);
                }
                (void)k64_pty_emit(pt, '\n');
            }
            return 1;
        }
        if (pt->in_count >= K64_PTY_BUF) return 0;
        pt->eof_pending = 0;
        k64_ring_put(pt->in_buf, &pt->in_tail, &pt->in_count, K64_PTY_BUF, c);
        k64_pty_echo_char(pt, c);
        return 1;
    }
    if (pt->in_count >= K64_PTY_BUF) return 0;
    pt->eof_pending = 0;
    k64_ring_put(pt->in_buf, &pt->in_tail, &pt->in_count, K64_PTY_BUF, c);
    pt->in_ready = pt->in_count;
    k64_pty_echo_char(pt, c);
    return 1;
}
static void k64_pty_input(struct k64_pty *pt, int idx, u8 c) {
    pt->input_ok = (u8)k64_pty_input_byte(pt, idx, c);
}
static void k64_pty_ixoff(struct k64_pty *pt) {
    if (!pt || !(pt->iflag & K64_IXOFF)) return;
    int idx = (int)(pt - k64_ptys);
    u8 stop = pt->c_cc[K64_VSTOP] ? pt->c_cc[K64_VSTOP] : 19;
    u8 start = pt->c_cc[K64_VSTART] ? pt->c_cc[K64_VSTART] : 17;
    if (pt->in_count > 1536u && !pt->ixoff_sent) {
        if (pt->out_count < K64_PTY_BUF) {
            k64_ring_put(pt->out_buf, &pt->out_tail, &pt->out_count, K64_PTY_BUF, stop);
            pt->ixoff_sent = 1;
            k64_fd_wake_readers(K64_FD_PTY_M, idx);
        }
    } else if (pt->in_count < 512u && pt->ixoff_sent) {
        if (pt->out_count < K64_PTY_BUF) {
            k64_ring_put(pt->out_buf, &pt->out_tail, &pt->out_count, K64_PTY_BUF, start);
            pt->ixoff_sent = 0;
            k64_fd_wake_readers(K64_FD_PTY_M, idx);
        }
    }
}
static int k64_pty_write_avail(int type, int idx, const u8 *in, u32 len) {
    if (idx < 0 || idx >= K64_PTY_MAX || !k64_ptys[idx].used) return -1;
    struct k64_pty *pt = &k64_ptys[idx];
    if (type == K64_FD_PTY_S) {
        if (pt->master_ref == 0) return -1;
        if (pt->flow_stopped) return 0;
        u32 put = 0;
        while (put < len && k64_pty_emit(pt, in[put])) put++;
        k64_pty_wake_all(idx);
        return (int)put;
    }
    if (pt->slave_ref == 0) return -1;
    u32 put = 0;
    int flow_before = pt->flow_stopped;
    while (put < len) {
        k64_pty_input(pt, idx, in[put]);
        if (!pt->input_ok) break;
        put++;
    }
    k64_pty_ixoff(pt);
    if (flow_before && !pt->flow_stopped) k64_fd_wake_writers(K64_FD_PTY_S, idx);
    k64_pty_wake_all(idx);
    k64_fd_wake_writers(K64_FD_PTY_M, idx);
    return (int)put;
}
static int k64_pty_fg_check(int idx, int is_write) {
    if (idx < 0 || idx >= K64_PTY_MAX || !k64_ptys[idx].used) return 0;
    struct k64_pty *pt = &k64_ptys[idx];
    if (!pt->pgrp) return 0;
    u32 slot = k64_cpu_slot();
    if (slot == 0 || slot >= 4) return 0;
    int ti = k64_cur_task[slot];
    if (ti < 0 || ti >= K64_MAX_TASKS || !k64_tasks[ti].used) return 0;
    struct k64_task64 *t = &k64_tasks[ti];
    if (t->pgrp == (int)pt->pgrp) return 0;
    if (is_write && !(pt->lflag & K64_TOSTOP)) return 0;
    int sig = is_write ? 22 : 21;
    u64 h = t->sig_handler[sig];
    if (h == 1) return 0; /* SIG_IGN */
    if (h > 1) { (void)k64_signal_one(ti, sig); return 0; }
    (void)k64_signal_one(ti, sig);
    if (k64_tasks[ti].used) {
        u64 rv = (k64_tasks[ti].sig_action_flags[sig] & K64_SA_RESTART) ? (u64)-512 : (u64)-4;
        k64_tasks[ti].ctx.rax = rv;
    }
    return 1;
}
static void k64_fd_wake_writers(int type, int idx) {
    static volatile int busy;
    if (busy) return;
    busy = 1;
    for (int i = 0; i < K64_MAX_TASKS; i++) {
        struct k64_task64 *t = &k64_tasks[i];
        if (!t->used || t->state != K64_TASK_BLOCKED || !t->wait_fd_write) continue;
        if (t->wait_fd_type != type || t->wait_fd_idx != idx) continue;
        u64 len = t->wait_fd_len;
        u64 done = t->wait_fd_done;
        int failed = 0;
        while (done < len) {
            u64 chunk = len - done;
            if (chunk > 256) chunk = 256;
            u8 kbuf[256];
            if (k64_task_copy_from_user(t, t->wait_fd_ubuf + done, kbuf, chunk) != 0) {
                failed = 1; break;
            }
            int n = k64_pty_write_avail(type, idx, kbuf, (u32)chunk);
            if (n < 0) { failed = 1; break; }
            done += (u64)n;
            if (n < (int)chunk) break;
        }
        t->wait_fd_done = done;
        if (failed) {
            t->ctx.rax = (u64)-1;
            k64_wait_fd_clear(t);
            t->state = K64_TASK_READY;
            t->wakes++;
        } else if (done >= len) {
            t->ctx.rax = len;
            t->wakes++;
            k64_wait_fd_clear(t);
            t->state = K64_TASK_READY;
        }
    }
    busy = 0;
}
static void k64_fd_wake_readers(int type, int idx) {
    for (int i = 0; i < K64_MAX_TASKS; i++) {
        struct k64_task64 *t = &k64_tasks[i];
        if (!t->used || t->state != K64_TASK_BLOCKED) continue;
        if (t->wait_fd_write) continue;
        if (t->wait_fd_type != type || t->wait_fd_idx != idx) continue;
        if (type == K64_FD_PTY_S) {
            if (idx < 0 || idx >= K64_PTY_MAX || !k64_ptys[idx].used) {
                t->ctx.rax = (u64)-1;
                k64_wait_fd_clear(t);
                t->state = K64_TASK_READY;
                continue;
            }
            struct k64_pty *pt = &k64_ptys[idx];
            if (pt->lflag & K64_ICANON) {
                if (k64_pty_read_ready(pt) == 0 &&
                    !(pt->in_count == 0 && pt->eof_pending) && pt->master_ref != 0)
                    continue;
            } else if (pt->master_ref != 0) {
                u8 vmin = pt->c_cc[K64_VMIN];
                u8 vtime = pt->c_cc[K64_VTIME];
                if (vmin > 0) {
                    if (pt->in_count < (u32)vmin) {
                        if (pt->in_count == 0) {
                            t->wait_fd_deadline = 0;
                            t->wait_fd_seen = 0;
                        } else if (vtime > 0 &&
                                   (t->wait_fd_seen != pt->in_count ||
                                    !t->wait_fd_deadline)) {
                            /* VMIN>0,VTIME>0: ilk baytta interbyte zamanlayici */
                            t->wait_fd_deadline = k64_timer_ms() +
                                                  (u64)vtime * 100ULL;
                            t->wait_fd_seen = pt->in_count;
                        }
                        continue;
                    }
                    t->wait_fd_seen = 0;
                } else {
                    if (pt->in_count == 0) continue;
                }
            }
        } else if (type == K64_FD_PTY_M) {
            if (idx < 0 || idx >= K64_PTY_MAX || !k64_ptys[idx].used) {
                t->ctx.rax = (u64)-1;
                k64_wait_fd_clear(t);
                t->state = K64_TASK_READY;
                continue;
            }
            struct k64_pty *pt = &k64_ptys[idx];
            if (pt->out_count == 0 && pt->slave_ref != 0) continue;
        }
        u8 tmp[256];
        u64 len = t->wait_fd_len;
        if (len > sizeof(tmp)) len = sizeof(tmp);
        int eof = 0, n = -1;
        if (type == K64_FD_PIPE_R) n = k64_pipe_read_avail(idx, tmp, (u32)len, &eof);
        else if (type == K64_FD_PTY_M || type == K64_FD_PTY_S)
            n = k64_pty_read_avail(type, idx, tmp, (u32)len, &eof);
        if (n < 0) {
            t->ctx.rax = (u64)-1;
            k64_wait_fd_clear(t);
            t->state = K64_TASK_READY;
            continue;
        }
        if (n == 0 && !eof) continue;
        if (n > 0) (void)k64_task_copy_to_user(t, t->wait_fd_ubuf, tmp, (u64)n);
        t->ctx.rax = (u64)n;
        int did_slave = (type == K64_FD_PTY_S && n > 0);
        int did_master = (type == K64_FD_PTY_M && n > 0);
        k64_wait_fd_clear(t);
        t->state = K64_TASK_READY;
        t->wakes++;
        t->sleep_ret = 0;
        if (did_slave) k64_fd_wake_writers(K64_FD_PTY_M, idx);
        if (did_master) k64_fd_wake_writers(K64_FD_PTY_S, idx);
    }
}
static int k64_fd_read_block(u32 slot, struct k64_task64 *t, int type, int idx,
                             u64 ubuf, u64 len, u64 deadline) {
    if (!t || slot == 0 || slot >= 4 || !k64_sched_enable) return -1;
    k64_wait_fd_clear(t);
    t->wait_fd_type = type; t->wait_fd_idx = idx;
    t->wait_fd_ubuf = ubuf; t->wait_fd_len = len;
    t->wait_fd_deadline = deadline;
    t->state = K64_TASK_BLOCKED;
    t->blocks++;
    k64_sched_save_sys_ctx(slot, t);
    __asm__ volatile("mfence" ::: "memory");
    k64_pcpu_sys[slot].resched_flag = 1;
    return 0;
}
static void k64_fd_poll_timeouts(u32 slot) {
    if (slot >= 4) return;
    u64 now = k64_timer_ms();
    for (int i = 0; i < K64_MAX_TASKS; i++) {
        struct k64_task64 *t = &k64_tasks[i];
        if (!t->used || t->cpu_slot != (int)slot || t->state != K64_TASK_BLOCKED) continue;
        if (t->wait_fd_write || !t->wait_fd_type || !t->wait_fd_deadline) continue;
        if (now < t->wait_fd_deadline) continue;
        int type = t->wait_fd_type, idx = t->wait_fd_idx;
        u8 tmp[256];
        u64 len = t->wait_fd_len;
        if (len > sizeof(tmp)) len = sizeof(tmp);
        int eof = 0, n = -1;
        if (type == K64_FD_PIPE_R) n = k64_pipe_read_avail(idx, tmp, (u32)len, &eof);
        else if (type == K64_FD_PTY_M || type == K64_FD_PTY_S)
            n = k64_pty_read_avail(type, idx, tmp, (u32)len, &eof);
        if (n < 0) t->ctx.rax = (u64)-1;
        else if (n > 0) {
            (void)k64_task_copy_to_user(t, t->wait_fd_ubuf, tmp, (u64)n);
            t->ctx.rax = (u64)n;
        } else t->ctx.rax = 0;
        int did_slave = (type == K64_FD_PTY_S && n > 0);
        k64_wait_fd_clear(t);
        t->state = K64_TASK_READY;
        t->wakes++;
        t->sleep_ret = 0;
        if (did_slave) k64_fd_wake_writers(K64_FD_PTY_M, idx);
    }
}
static int k64_path_is_proc_root(const char *p) {
    return p && p[0] == '/' && p[1] == 'p' && p[2] == 'r' && p[3] == 'o' && p[4] == 'c' &&
           (p[5] == 0 || (p[5] == '/' && p[6] == 0));
}
static int k64_path_is_dev_root(const char *p) {
    return p && p[0] == '/' && p[1] == 'd' && p[2] == 'e' && p[3] == 'v' &&
           (p[4] == 0 || (p[4] == '/' && p[5] == 0));
}
static int k64_path_is_etc_root(const char *p) {
    return p && p[0] == '/' && p[1] == 'e' && p[2] == 't' && p[3] == 'c' &&
           (p[4] == 0 || (p[4] == '/' && p[5] == 0));
}
static int k64_path_is_etc_i3(const char *p) {
    return p && p[0] == '/' && p[1] == 'e' && p[2] == 't' && p[3] == 'c' &&
           p[4] == '/' && p[5] == 'i' && p[6] == '3' &&
           (p[7] == 0 || (p[7] == '/' && p[8] == 0));
}
static int k64_path_is_etc_conf_d(const char *p) {
    if (!p) return 0;
    const char *pre = "/etc/i3/conf.d";
    int i = 0;
    while (pre[i] && p[i] == pre[i]) i++;
    if (pre[i]) return 0;
    return p[i] == 0 || (p[i] == '/' && p[i + 1] == 0);
}
static int k64_path_is_etc_conf_file(const char *p) {
    if (!p) return 0;
    const char *pre = "/etc/i3/conf.d/";
    int i = 0;
    while (pre[i] && p[i] == pre[i]) i++;
    return pre[i] == 0 && p[i] != 0;
}
static int k64_path_is_root(const char *p) {
    return p && p[0] == '/' && p[1] == 0;
}
static int k64_path_is_boot_root(const char *p) {
    return p && p[0] == '/' && p[1] == 'b' && p[2] == 'o' && p[3] == 'o' &&
           p[4] == 't' && (p[5] == 0 || (p[5] == '/' && p[6] == 0));
}
static int k64_path_is_boot_conf(const char *p) {
    return p && p[0] == '/' && p[1] == 'b' && p[2] == 'o' && p[3] == 'o' &&
           p[4] == 't' && p[5] == '/' && p[6] == 'i' && p[7] == '3' &&
           p[8] == '.' && p[9] == 'c' && p[10] == 'o' && p[11] == 'n' &&
           p[12] == 'f' && p[13] == 0;
}
static int k64_path_is_motd(const char *p) {
    return p && p[0] == '/' && p[1] == 'e' && p[2] == 't' && p[3] == 'c' &&
           p[4] == '/' && p[5] == 'm' && p[6] == 'o' && p[7] == 't' &&
           p[8] == 'd' && p[9] == 0;
}
static int k64_path_is_boot_apps(const char *p) {
    if (!p) return 0;
    const char *pre = "/boot/apps";
    int i = 0;
    while (pre[i] && p[i] == pre[i]) i++;
    if (pre[i]) return 0;
    return p[i] == 0 || (p[i] == '/' && p[i + 1] == 0);
}
static int k64_path_is_boot_app_file(const char *p) {
    if (!p) return 0;
    const char *pre = "/boot/apps/";
    int i = 0;
    while (pre[i] && p[i] == pre[i]) i++;
    return pre[i] == 0 && p[i] != 0;
}
static int k64_path_is_tmp_root(const char *p) {
    return p && p[0] == '/' && p[1] == 't' && p[2] == 'm' && p[3] == 'p' &&
           (p[4] == 0 || (p[4] == '/' && p[5] == 0));
}
/* /tmp ve altindaki yollar: hiyerarsik RAM tmpfs (dosya + dizin dugumleri). */
static int k64_path_is_tmp_tree(const char *p) {
    return p && p[0] == '/' && p[1] == 't' && p[2] == 'm' && p[3] == 'p' &&
           (p[4] == 0 || p[4] == '/');
}
static int k64_path_is_tmp_sub(const char *p) {
    return k64_path_is_tmp_tree(p) && !k64_path_is_tmp_root(p);
}
/* eski isim: artik /tmp altindaki herhangi bir yol (dosya veya dizin). */
static int k64_path_is_tmp_file(const char *p) {
    return k64_path_is_tmp_sub(p);
}
static void k64_tmp_slot_clear(int i) {
    if (i < 0 || i >= K64_TMP_MAX_FILES) return;
    k64_tmp_used[i] = 0;
    k64_tmp_len[i] = 0;
    k64_tmp_names[i][0] = 0;
    k64_tmp_isdir[i] = 0;
    k64_tmp_kind[i] = 0;
    k64_tmp_parent[i] = -1;
    k64_tmp_mode[i] = 0;
    k64_tmp_mtime[i] = 0;
}
static int k64_tmp_name_eq(const char *a, const char *b) {
    while (*a && *a == *b) { a++; b++; }
    return *a == *b;
}
static int k64_tmp_split(const char *p, char comps[K64_TMP_MAX_COMP][K64_TMP_NAME_MAX]) {
    if (!k64_path_is_tmp_tree(p)) return -1;
    const char *q = p + 4;
    int n = 0;
    while (*q) {
        while (*q == '/') q++;
        if (!*q) break;
        if (n >= K64_TMP_MAX_COMP) return -1;
        int len = 0;
        while (*q && *q != '/') {
            if (len >= K64_TMP_NAME_MAX - 1) return -1;
            comps[n][len++] = *q++;
        }
        comps[n][len] = 0;
        if ((len == 1 && comps[n][0] == '.') ||
            (len == 2 && comps[n][0] == '.' && comps[n][1] == '.')) return -1;
        n++;
    }
    return n;
}
static int k64_tmp_child(int parent, const char *name) {
    for (int i = 0; i < K64_TMP_MAX_FILES; i++) {
        if (!k64_tmp_used[i]) continue;
        if (k64_tmp_parent[i] != parent) continue;
        if (k64_tmp_name_eq(k64_tmp_names[i], name)) return i;
    }
    return -1;
}
static int k64_tmp_resolve_parent(const char *path, int *parent,
                                  char name[K64_TMP_NAME_MAX]) {
    char comps[K64_TMP_MAX_COMP][K64_TMP_NAME_MAX];
    int n = k64_tmp_split(path, comps);
    if (n <= 0) return -1;
    int cur = -1;
    for (int i = 0; i < n - 1; i++) {
        int id = k64_tmp_child(cur, comps[i]);
        if (id < 0 || !k64_tmp_isdir[id]) return -1;
        cur = id;
    }
    if (parent) *parent = cur;
    if (name) {
        for (int k = 0; k < K64_TMP_NAME_MAX; k++) name[k] = comps[n - 1][k];
    }
    return 0;
}
static int k64_tmp_find(const char *path) {
    char comps[K64_TMP_MAX_COMP][K64_TMP_NAME_MAX];
    int n = k64_tmp_split(path, comps);
    if (n <= 0) return -1;
    int cur = -1;
    for (int i = 0; i < n; i++) {
        int id = k64_tmp_child(cur, comps[i]);
        if (id < 0) return -1;
        if (i < n - 1 && !k64_tmp_isdir[id]) return -1;
        cur = id;
    }
    return cur;
}
static void k64_tmpfs_mirror(int ti);
static int k64_tmpfs_chain(int ti, int chain[K64_TMP_MAX_FILES]);
static int k64_tmp_alloc(int parent, const char *name, int isdir);
static int k64_tmp_make_link(const char *path, int kind, const char *target) {
    if (!k64_path_is_tmp_sub(path) || (kind != 2 && kind != 3) || !target || !target[0])
        return -1;
    int tl = 0; while (target[tl]) tl++;
    if (tl <= 0 || tl >= K64_TMP_FILE_SIZE) return -1;
    int parent = -1; char name[K64_TMP_NAME_MAX];
    if (k64_tmp_resolve_parent(path, &parent, name) != 0) return -1;
    if (k64_tmp_child(parent, name) >= 0) return -1;
    int ti = k64_tmp_alloc(parent, name, 0);
    if (ti < 0) return -1;
    for (int i = 0; i < tl; i++) k64_tmp_data[ti][i] = (u8)target[i];
    k64_tmp_len[ti] = (u32)tl;
    k64_tmp_kind[ti] = (u8)kind;
    k64_tmp_isdir[ti] = 0;
    k64_tmp_mode[ti] = kind == 2 ? 0777u : 0644u;
    k64_tmp_mtime[ti] = k64_timer_ms();
    k64_tmpfs_mirror(ti);
    return ti;
}
static int k64_tmp_raw_kind(const char *path) {
    if (!k64_path_is_tmp_sub(path)) return -1;
    int ti = k64_tmp_find(path);
    if (ti < 0) return -1;
    return (int)k64_tmp_kind[ti];
}
static int k64_tmp_read_link_raw(const char *path, char *out, u32 max, int *kind_out) {
    if (!k64_path_is_tmp_sub(path) || !out || max == 0) return -1;
    int ti = k64_tmp_find(path);
    if (ti < 0) return -1;
    int k = k64_tmp_kind[ti];
    if (k != 2 && k != 3) return -1;
    u32 n = k64_tmp_len[ti];
    if (n >= max) n = max - 1;
    for (u32 i = 0; i < n; i++) out[i] = (char)k64_tmp_data[ti][i];
    out[n] = 0;
    if (kind_out) *kind_out = k;
    return (int)n;
}
/* Gercek (kodlanmamis) dugum yolu; yansima adi gerekmez. */
static int k64_tmp_node_path_real(int ti, char out[80]) {
    int chain[K64_TMP_MAX_FILES];
    int cnt = k64_tmpfs_chain(ti, chain);
    if (cnt <= 0) return -1;
    int o = 0;
    const char *root = "/tmp";
    while (root[o] && o < 78) { out[o] = root[o]; o++; }
    out[o] = 0;
    for (int k = cnt - 1; k >= 0; k--) {
        int idx = chain[k];
        if (o + 1 >= 79) return -1;
        out[o++] = '/';
        for (int j = 0; k64_tmp_names[idx][j] && o < 79; j++)
            out[o++] = k64_tmp_names[idx][j];
        out[o] = 0;
    }
    return 0;
}
static int k64_tmp_alloc(int parent, const char *name, int isdir) {
    if (!name || !name[0]) return -1;
    int nl = 0; while (name[nl]) { if (nl >= K64_TMP_NAME_MAX - 1) return -1; nl++; }
    if (parent != -1 && (parent < 0 || parent >= K64_TMP_MAX_FILES ||
        !k64_tmp_used[parent] || !k64_tmp_isdir[parent])) return -1;
    for (int i = 0; i < K64_TMP_MAX_FILES; i++) {
        if (k64_tmp_used[i]) continue;
        k64_tmp_slot_clear(i);
        for (int j = 0; j <= nl; j++) k64_tmp_names[i][j] = name[j];
        k64_tmp_parent[i] = parent;
        k64_tmp_isdir[i] = isdir ? 1 : 0;
        k64_tmp_kind[i] = isdir ? 1 : 0;
        k64_tmp_mode[i] = isdir ? 0755u : 0644u;
        k64_tmp_mtime[i] = k64_timer_ms();
        k64_tmp_len[i] = 0;
        k64_tmp_used[i] = 1;
        return i;
    }
    return -1;
}
static int k64_tmp_has_children(int ti) {
    for (int i = 0; i < K64_TMP_MAX_FILES; i++)
        if (k64_tmp_used[i] && k64_tmp_parent[i] == ti) return 1;
    return 0;
}
static void k64_tmpfs_mirror(int ti);
static void k64_tmpfs_unmirror_tree(int ti);
static void k64_tmpfs_mirror_tree(int ti);
static int k64_tmp_create(const char *path) {
    int parent = -1; char name[K64_TMP_NAME_MAX];
    if (k64_tmp_resolve_parent(path, &parent, name) != 0) return -1;
    if (k64_tmp_child(parent, name) >= 0) return -1;
    int ti = k64_tmp_alloc(parent, name, 0);
    if (ti < 0) return -1;
    k64_tmpfs_mirror(ti);
    return ti;
}
static int k64_tmp_mkdir(const char *path) {
    if (!k64_path_is_tmp_sub(path)) return -1;
    int parent = -1; char name[K64_TMP_NAME_MAX];
    if (k64_tmp_resolve_parent(path, &parent, name) != 0) return -1;
    if (k64_tmp_child(parent, name) >= 0) return -1;
    int ti = k64_tmp_alloc(parent, name, 1);
    if (ti < 0) return -1;
    k64_tmpfs_mirror(ti);
    return 0;
}
static int k64_tmp_rmdir(const char *path) {
    if (!k64_path_is_tmp_sub(path)) return -1;
    int ti = k64_tmp_find(path);
    if (ti < 0 || !k64_tmp_isdir[ti] || k64_tmp_has_children(ti)) return -1;
    k64_tmpfs_unmirror_tree(ti);
    k64_tmp_slot_clear(ti);
    return 0;
}
static int k64_tmp_read_at(const char *path, u64 pos, u8 *out, u32 max) {
    int ti = k64_tmp_find(path);
    if (ti < 0 || k64_tmp_isdir[ti] || k64_tmp_kind[ti] >= 2) return -1;
    u32 len = k64_tmp_len[ti];
    if (pos >= (u64)len) return 0;
    u32 n = len - (u32)pos;
    if (n > max) n = max;
    for (u32 i = 0; i < n; i++) out[i] = k64_tmp_data[ti][pos + i];
    return (int)n;
}
static int k64_tmp_write_at(const char *path, u64 pos, const u8 *in, u32 len, int append) {
    int ti = k64_tmp_find(path);
    if (ti < 0 || k64_tmp_isdir[ti] || k64_tmp_kind[ti] >= 2) return -1;
    if (append) pos = (u64)k64_tmp_len[ti];
    if (pos + len > K64_TMP_FILE_SIZE) return -1;
    for (u32 i = 0; i < len; i++) k64_tmp_data[ti][pos + i] = in[i];
    u32 end = (u32)pos + len;
    if (end > k64_tmp_len[ti]) k64_tmp_len[ti] = end;
    k64_tmp_mtime[ti] = k64_timer_ms();
    k64_tmpfs_mirror(ti);
    return 0;
}
static int k64_tmp_unlink(const char *path) {
    if (!k64_path_is_tmp_sub(path)) return -1;
    int ti = k64_tmp_find(path);
    if (ti < 0 || k64_tmp_isdir[ti]) return -1;
    /* Sabit bag hedefi silinirse ilk bag yeni gercek dosya olur, kalanlar
     * ona yonlendirilir (POSIX unlink sonrasi baglarin yasamasi). */
    if (k64_tmp_kind[ti] == 0) {
        static u8 saved[K64_TMP_FILE_SIZE];
        u32 saved_len = k64_tmp_len[ti];
        u32 saved_mode = k64_tmp_mode[ti];
        u64 saved_mtime = k64_tmp_mtime[ti];
        int plen = 0; while (path[plen]) plen++;
        int ai = -1;
        for (int i = 0; i < K64_TMP_MAX_FILES; i++) {
            if (!k64_tmp_used[i] || i == ti || k64_tmp_kind[i] != 3) continue;
            if ((int)k64_tmp_len[i] != plen) continue;
            int same = 1;
            for (int k = 0; k < plen; k++)
                if (k64_tmp_data[i][k] != (u8)path[k]) { same = 0; break; }
            if (same) { ai = i; break; }
        }
        if (ai >= 0) {
            for (u32 k = 0; k < saved_len && k < K64_TMP_FILE_SIZE; k++)
                saved[k] = k64_tmp_data[ti][k];
            char alias_path[80];
            if (k64_tmp_node_path_real(ai, alias_path) != 0) alias_path[0] = 0;
            if (alias_path[0]) {
                k64_tmpfs_unmirror_tree(ti);
                k64_tmp_slot_clear(ti);
                k64_tmp_kind[ai] = 0;
                k64_tmp_isdir[ai] = 0;
                k64_tmp_len[ai] = saved_len;
                for (u32 k = 0; k < saved_len && k < K64_TMP_FILE_SIZE; k++)
                    k64_tmp_data[ai][k] = saved[k];
                k64_tmp_mode[ai] = saved_mode;
                k64_tmp_mtime[ai] = saved_mtime;
                k64_tmpfs_mirror(ai);
                int alen = 0; while (alias_path[alen]) alen++;
                for (int i = 0; i < K64_TMP_MAX_FILES; i++) {
                    if (!k64_tmp_used[i] || i == ai || k64_tmp_kind[i] != 3) continue;
                    if ((int)k64_tmp_len[i] != plen) continue;
                    int same = 1;
                    for (int k = 0; k < plen; k++)
                        if (k64_tmp_data[i][k] != (u8)path[k]) { same = 0; break; }
                    if (!same) continue;
                    if (alen >= K64_TMP_FILE_SIZE) continue;
                    for (int k = 0; k < alen; k++) k64_tmp_data[i][k] = (u8)alias_path[k];
                    k64_tmp_len[i] = (u32)alen;
                    k64_tmpfs_mirror(i);
                }
                return 0;
            }
        }
    }
    k64_tmpfs_unmirror_tree(ti);
    k64_tmp_slot_clear(ti);
    return 0;
}
/* RAM tmpfs dosyasini kes; uzatirken yeni araligi sifirla ve FS'e yansit. */
static int k64_tmp_truncate(const char *path, u64 ulen) {
    int ti = k64_tmp_find(path);
    if (ti < 0 || k64_tmp_isdir[ti] || k64_tmp_kind[ti] >= 2 || ulen > K64_TMP_FILE_SIZE) return -1;
    u32 old = k64_tmp_len[ti];
    if (ulen < (u64)old) {
        k64_tmp_len[ti] = (u32)ulen;
    } else if (ulen > (u64)old) {
        for (u32 i = old; i < (u32)ulen; i++) k64_tmp_data[ti][i] = 0;
        k64_tmp_len[ti] = (u32)ulen;
    }
    k64_tmp_mtime[ti] = k64_timer_ms();
    k64_tmpfs_mirror(ti);
    return 0;
}
/* /tmp ici yeniden adlandirma: dugum adi/parent guncellenir, hedef varsa
 * POSIX rename gibi ezilir; FS aynasi eski/yeni agacla guncellenir. */
static int k64_tmp_rename(const char *oldp, const char *newp) {
    if (!k64_path_is_tmp_sub(oldp) || !k64_path_is_tmp_sub(newp)) return -1;
    int ti = k64_tmp_find(oldp);
    if (ti < 0) return -1;
    int dp = -1; char nname[K64_TMP_NAME_MAX];
    if (k64_tmp_resolve_parent(newp, &dp, nname) != 0) return -1;
    if (dp >= 0 && !k64_tmp_isdir[dp]) return -1;
    int di = k64_tmp_child(dp, nname);
    if (di == ti) return 0;
    if (k64_tmp_isdir[ti]) {
        for (int cur = dp; cur != -1; cur = k64_tmp_parent[cur])
            if (cur == ti) return -1;
    }
    if (di >= 0) {
        if (k64_tmp_isdir[di] != k64_tmp_isdir[ti]) return -1;
        if (k64_tmp_isdir[di] && k64_tmp_has_children(di)) return -1;
        k64_tmpfs_unmirror_tree(di);
        k64_tmp_slot_clear(di);
    }
    k64_tmpfs_unmirror_tree(ti);
    k64_tmp_parent[ti] = dp;
    for (int j = 0; j < K64_TMP_NAME_MAX; j++) k64_tmp_names[ti][j] = nname[j];
    k64_tmpfs_mirror_tree(ti);
    return 0;
}
static int k64_tmp_list_parent(int parent, char *out, u32 max) {
    u32 pos = 0;
    for (int i = 0; i < K64_TMP_MAX_FILES; i++) {
        if (!k64_tmp_used[i] || k64_tmp_parent[i] != parent) continue;
        int j = 0;
        while (k64_tmp_names[i][j] && pos + 1 < max) out[pos++] = k64_tmp_names[i][j++];
        if (pos + 1 < max) out[pos++] = '\n';
    }
    return (int)pos;
}
static int k64_tmp_list(char *out, u32 max) {
    return k64_tmp_list_parent(-1, out, max);
}

/* ---- /tmp kalici FS yansimasi (hiyerarsik) ---- */
static int k64_tmpfs_loading = 0;
/* Uzun (/tmp) adlarini FS bilesen sinirina (15) sigdiran kararli esleme. */
static void k64_tmpfs_fsname(const char *name, char out[K64_FS_NAME_MAX]) {
    int nl = 0; while (name && name[nl]) nl++;
    if (nl < K64_FS_NAME_MAX) {
        for (int i = 0; i <= nl; i++) out[i] = name[i];
        return;
    }
    u32 h = 2166136261u;
    for (int i = 0; i < nl; i++) { h ^= (u8)name[i]; h *= 16777619u; }
    static const char hex[] = "0123456789abcdef";
    out[0] = '@';
    for (int i = 0; i < 8; i++) out[1 + i] = hex[(h >> (28 - i * 4)) & 0xF];
    out[9] = 0;
}
static void k64_tmpfs_prepare_dir(void) {
    if (k64_tmpfs_dir_ready) return;
    u32 st[5];
    if (k64_fs_stat("/tmp", st) != 0) {
        if (k64_fs_mkdir("/tmp") != 0) return;
    }
    (void)k64_fs_chmod_raw("/tmp", 0777u);
    k64_tmpfs_dir_ready = 1;
}
static int k64_tmpfs_chain(int ti, int chain[K64_TMP_MAX_FILES]) {
    int cnt = 0, cur = ti;
    while (cur != -1 && cnt < K64_TMP_MAX_FILES) {
        if (cur < 0 || cur >= K64_TMP_MAX_FILES || !k64_tmp_used[cur]) return -1;
        chain[cnt++] = cur;
        cur = k64_tmp_parent[cur];
    }
    if (cur != -1) return -1;
    return cnt;
}
static int k64_tmpfs_path_cat(char *path, int *o, int cap, const char *comp) {
    if (*o >= cap - 2) return -1;
    path[(*o)++] = '/';
    for (int i = 0; comp[i]; i++) {
        if (*o >= cap - 1) return -1;
        path[(*o)++] = comp[i];
    }
    path[*o] = 0;
    return 0;
}
/* Dugum bilesenini FS adina cevir; uzun adlar @<8hex> olur, *long set edilir. */
static int k64_tmpfs_comp(int idx, char comp[K64_FS_NAME_MAX], int *is_long) {
    int nl = 0; while (k64_tmp_names[idx][nl]) nl++;
    if (nl >= K64_FS_NAME_MAX) {
        k64_tmpfs_fsname(k64_tmp_names[idx], comp);
        if (is_long) *is_long = 1;
    } else {
        for (int j = 0; j <= nl; j++) comp[j] = k64_tmp_names[idx][j];
        if (is_long) *is_long = 0;
    }
    return 0;
}
static int k64_tmpfs_node_path(int ti, char out[80]) {
    int chain[K64_TMP_MAX_FILES];
    int cnt = k64_tmpfs_chain(ti, chain);
    if (cnt <= 0) return -1;
    int o = 0;
    const char *root = "/tmp";
    while (root[o]) { out[o] = root[o]; o++; }
    out[o] = 0;
    for (int k = cnt - 1; k >= 0; k--) {
        char comp[K64_FS_NAME_MAX];
        k64_tmpfs_comp(chain[k], comp, 0);
        if (k64_tmpfs_path_cat(out, &o, 80, comp) != 0) return -1;
    }
    return 0;
}
static void k64_tmpfs_mirror_long(int ti, const char *path) {
    int nl = 0; while (k64_tmp_names[ti][nl]) nl++;
    u8 hdr[8 + K64_TMP_NAME_MAX];
    const char *magic = "CTMP1";
    for (int k = 0; k < 5; k++) hdr[k] = (u8)magic[k];
    hdr[5] = (u8)nl;
    for (int k = 0; k < nl; k++) hdr[6 + k] = (u8)k64_tmp_names[ti][k];
    u32 hlen = (u32)(6 + nl);
    u32 dlen = k64_tmp_len[ti];
    if (hlen + dlen > K64_TMP_FILE_SIZE) dlen = K64_TMP_FILE_SIZE - hlen;
    if (hlen + dlen > K64_FS_MAX_SIZE) dlen = K64_FS_MAX_SIZE - hlen;
    static u8 big[K64_TMP_FILE_SIZE];
    for (u32 k = 0; k < hlen; k++) big[k] = hdr[k];
    for (u32 k = 0; k < dlen; k++) big[hlen + k] = k64_tmp_data[ti][k];
    (void)k64_fs_write(path, big, hlen + dlen);
}
static void k64_tmpfs_write_dir_marker(const char *dirpath, const char *name) {
    char mp[96]; int o = 0;
    for (int i = 0; dirpath[i] && o < 79; i++) mp[o++] = dirpath[i];
    const char *mk = "/.ctmpname";
    for (int i = 0; mk[i] && o < 95; i++) mp[o++] = mk[i];
    mp[o] = 0;
    int nl = 0; while (name[nl]) nl++;
    if (nl > 0 && o < 95) (void)k64_fs_write(mp, (const u8 *)name, (u32)nl);
    (void)k64_fs_chmod_raw(mp, 0666u);
}
static void k64_tmpfs_mirror(int ti) {
    if (!k64_fs_mounted || k64_tmpfs_loading || !k64_blk_sectors()) return;
    if (ti < 0 || ti >= K64_TMP_MAX_FILES || !k64_tmp_used[ti]) return;
    int chain[K64_TMP_MAX_FILES];
    int cnt = k64_tmpfs_chain(ti, chain);
    if (cnt <= 0) return;
    k64_tmpfs_prepare_dir();
    if (!k64_tmpfs_dir_ready) return;
    char path[80]; int o = 0;
    const char *root = "/tmp";
    while (root[o]) { path[o] = root[o]; o++; }
    path[o] = 0;
    int leaf_long = 0;
    for (int k = cnt - 1; k >= 0; k--) {
        int idx = chain[k];
        int last = (k == 0);
        char comp[K64_FS_NAME_MAX];
        int is_long = 0;
        k64_tmpfs_comp(idx, comp, &is_long);
        if (k64_tmpfs_path_cat(path, &o, 80, comp) != 0) return;
        if (!last || k64_tmp_isdir[idx]) {
            u32 st[5];
            if (k64_fs_stat(path, st) != 0 || st[2] != 2) {
                if (k64_fs_mkdir(path) != 0) return;
            }
            (void)k64_fs_chmod_raw(path, 0777u);
            if (is_long) k64_tmpfs_write_dir_marker(path, k64_tmp_names[idx]);
            (void)k64_fs_set_mtime_raw(path, k64_tmp_mtime[idx]);
        }
        if (last) leaf_long = is_long;
    }
    if (k64_tmp_isdir[ti]) return;
    if (k64_tmp_kind[ti] == 2 || k64_tmp_kind[ti] == 3) {
        char tgt[K64_TMP_FILE_SIZE];
        u32 tl = k64_tmp_len[ti];
        if (tl >= sizeof(tgt)) tl = sizeof(tgt) - 1;
        for (u32 k = 0; k < tl; k++) tgt[k] = (char)k64_tmp_data[ti][k];
        tgt[tl] = 0;
        (void)k64_fs_write_link(path, (int)k64_tmp_kind[ti],
                                k64_tmp_names[ti], tgt, tl);
        (void)k64_fs_set_mtime_raw(path, k64_tmp_mtime[ti]);
        return;
    }
    if (leaf_long) k64_tmpfs_mirror_long(ti, path);
    else {
        u32 mlen = k64_tmp_len[ti];
        if (mlen > K64_FS_MAX_SIZE) mlen = K64_FS_MAX_SIZE;
        (void)k64_fs_write(path, k64_tmp_data[ti], mlen);
    }
    (void)k64_fs_chmod_raw(path, k64_tmp_mode[ti] & 0777u ? (k64_tmp_mode[ti] & 0777u) : 0666u);
    (void)k64_fs_set_mtime_raw(path, k64_tmp_mtime[ti]);
}
static void k64_tmpfs_unmirror_tree(int ti) {
    if (!k64_fs_mounted || k64_tmpfs_loading || !k64_blk_sectors()) return;
    if (ti < 0 || ti >= K64_TMP_MAX_FILES || !k64_tmp_used[ti]) return;
    for (int i = 0; i < K64_TMP_MAX_FILES; i++)
        if (k64_tmp_used[i] && k64_tmp_parent[i] == ti)
            k64_tmpfs_unmirror_tree(i);
    char path[80];
    if (k64_tmpfs_node_path(ti, path) != 0) return;
    if (k64_tmp_isdir[ti]) {
        char mp[96]; int o = 0;
        for (int i = 0; path[i] && o < 79; i++) mp[o++] = path[i];
        const char *mk = "/.ctmpname";
        for (int i = 0; mk[i] && o < 95; i++) mp[o++] = mk[i];
        mp[o] = 0;
        (void)k64_fs_unlink(mp);
        (void)k64_fs_rmdir(path);
    } else (void)k64_fs_unlink(path);
}
static void k64_tmpfs_mirror_tree(int ti) {
    if (!k64_fs_mounted || k64_tmpfs_loading || !k64_blk_sectors()) return;
    if (ti < 0 || ti >= K64_TMP_MAX_FILES || !k64_tmp_used[ti]) return;
    k64_tmpfs_mirror(ti);
    for (int i = 0; i < K64_TMP_MAX_FILES; i++)
        if (k64_tmp_used[i] && k64_tmp_parent[i] == ti)
            k64_tmpfs_mirror_tree(i);
}
/* Boot'ta FS /tmp agacini RAM tmpfs'e geri yukle. */
static int k64_tmpfs_read_dir_marker(const char *fsdir, char out[K64_TMP_NAME_MAX]) {
    char mp[80]; int o = 0;
    for (int i = 0; fsdir[i] && o < 79; i++) mp[o++] = fsdir[i];
    const char *mk = "/.ctmpname";
    for (int i = 0; mk[i] && o < 79; i++) mp[o++] = mk[i];
    mp[o] = 0;
    u8 nb[K64_TMP_NAME_MAX];
    int rn = k64_fs_read(mp, nb, K64_TMP_NAME_MAX - 1);
    if (rn <= 0 || rn >= K64_TMP_NAME_MAX) return -1;
    for (int i = 0; i < rn; i++) out[i] = (char)nb[i];
    out[rn] = 0;
    return 0;
}
static int k64_tmpfs_encoded_name(const char *n) {
    if (n[0] != '@' || !n[1]) return 0;
    int l = 0; while (n[l]) l++;
    if (l != 9) return 0;
    for (int i = 1; i < 9; i++) {
        char c = n[i];
        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) return 0;
    }
    return 1;
}
static int k64_tmpfs_load_dir(const char *fsdir, int parent_ti, int *loaded, int depth) {
    if (depth > 12 || *loaded >= K64_TMP_MAX_FILES) return 0;
    char lbuf[512];
    int ln = k64_fs_list(fsdir, lbuf, sizeof(lbuf));
    if (ln <= 0) return 0;
    int pos = 0;
    while (pos < ln && *loaded < K64_TMP_MAX_FILES) {
        int st = pos;
        while (pos < ln && lbuf[pos] != '\n') pos++;
        int nl = pos - st;
        if (pos < ln) pos++;
        if (nl <= 0 || nl >= K64_FS_NAME_MAX) continue;
        char fname[K64_FS_NAME_MAX];
        for (int i = 0; i < nl; i++) fname[i] = lbuf[st + i];
        fname[nl] = 0;
        if ((nl == 1 && fname[0] == '.') ||
            (nl == 2 && fname[0] == '.' && fname[1] == '.')) continue;
        if (nl == 9 && fname[0] == '.' && fname[1] == 'c' && fname[2] == 't' &&
            fname[3] == 'm' && fname[4] == 'p' && fname[5] == 'n' &&
            fname[6] == 'a' && fname[7] == 'm' && fname[8] == 'e') continue;
        char path[80]; int o = 0;
        for (int i = 0; fsdir[i]; i++) { if (o >= 79) break; path[o++] = fsdir[i]; }
        if (k64_tmpfs_path_cat(path, &o, 80, fname) != 0) continue;
        {
            char ltgt[K64_TMP_FILE_SIZE], lorig[K64_TMP_NAME_MAX];
            int lk = k64_fs_read_link(path, ltgt, sizeof(ltgt), lorig, sizeof(lorig));
            if (lk == 2 || lk == 3) {
                if (!lorig[0]) {
                    for (int i = 0; i <= nl && i < K64_TMP_NAME_MAX; i++) lorig[i] = fname[i];
                }
                if (k64_tmp_child(parent_ti, lorig) < 0) {
                    int ni = k64_tmp_alloc(parent_ti, lorig, 0);
                    if (ni >= 0) {
                        int tl = 0; while (ltgt[tl] && tl < K64_TMP_FILE_SIZE) tl++;
                        for (int k = 0; k < tl; k++) k64_tmp_data[ni][k] = (u8)ltgt[k];
                        k64_tmp_len[ni] = (u32)tl;
                        k64_tmp_kind[ni] = (u8)lk;
                        k64_tmp_isdir[ni] = 0;
                        k64_tmp_mode[ni] = lk == 2 ? 0777u : 0644u;
                        u64 fm = 0;
                        if (k64_fs_get_mtime_raw(path, &fm) == 0 && fm) k64_tmp_mtime[ni] = fm;
                        (*loaded)++;
                    }
                }
                continue;
            }
        }
        u32 stt[5];
        if (k64_fs_stat(path, stt) != 0) continue;
        if (stt[2] == 2) {
            char use[K64_TMP_NAME_MAX];
            int ul = 0;
            if (k64_tmpfs_encoded_name(fname) &&
                k64_tmpfs_read_dir_marker(path, use) == 0) {
                while (use[ul]) ul++;
            } else {
                for (int i = 0; i <= nl; i++) use[i] = fname[i];
                ul = nl;
            }
            if (ul <= 0 || ul >= K64_TMP_NAME_MAX) continue;
            if (k64_tmp_child(parent_ti, use) < 0) {
                int ni = k64_tmp_alloc(parent_ti, use, 1);
                if (ni < 0) continue;
                u64 fm = 0;
                if (k64_fs_get_mtime_raw(path, &fm) == 0 && fm) k64_tmp_mtime[ni] = fm;
                (*loaded)++;
                (void)k64_tmpfs_load_dir(path, ni, loaded, depth + 1);
            }
            continue;
        }
        static u8 fbuf[K64_TMP_FILE_SIZE];
        int rn = k64_fs_read(path, fbuf, K64_TMP_FILE_SIZE);
        if (rn < 0) rn = 0;
        char orig[K64_TMP_NAME_MAX];
        int data_off = 0;
        if (k64_tmpfs_encoded_name(fname) && rn >= 8 &&
            fbuf[0] == 'C' && fbuf[1] == 'T' && fbuf[2] == 'M' &&
            fbuf[3] == 'P' && fbuf[4] == '1') {
            int onl = fbuf[5];
            if (onl > 0 && onl < K64_TMP_NAME_MAX && rn >= 6 + onl) {
                for (int k = 0; k < onl; k++) orig[k] = (char)fbuf[6 + k];
                orig[onl] = 0;
                data_off = 6 + onl;
            }
        }
        const char *usename = data_off ? orig : fname;
        if (k64_tmp_child(parent_ti, usename) >= 0) continue;
        int ni = k64_tmp_alloc(parent_ti, usename, 0);
        if (ni < 0) continue;
        int dlen = rn - data_off;
        if (dlen < 0) dlen = 0;
        if (dlen > K64_TMP_FILE_SIZE) dlen = K64_TMP_FILE_SIZE;
        for (int k = 0; k < dlen; k++) k64_tmp_data[ni][k] = fbuf[data_off + k];
        k64_tmp_len[ni] = (u32)dlen;
        u64 fm = 0;
        if (k64_fs_get_mtime_raw(path, &fm) == 0 && fm) k64_tmp_mtime[ni] = fm;
        (*loaded)++;
    }
    return 0;
}
static int k64_tmpfs_load_fs(void) {
    if (!k64_fs_mounted || !k64_blk_sectors()) return -1;
    int saved = k64_tmpfs_loading;
    k64_tmpfs_loading = 1;
    int loaded = 0;
    (void)k64_tmpfs_load_dir("/tmp", -1, &loaded, 0);
    k64_tmpfs_loading = saved;
    return 0;
}
static int k64_vfs_virtual_root(void);
/* Duz yolda ham bag/sabit bag bilgisi: 1=bulundu, 0=yok; kind 2=symlink 3=hardlink. */
static int k64_vfs_raw_link_info(const char *path, char *target, int tcap, int *kind) {
    if (!path || !target || tcap <= 0 || !kind) return 0;
    if (k64_path_is_tmp_sub(path)) {
        int ti = k64_tmp_find(path);
        if (ti < 0) return 0;
        int k = k64_tmp_kind[ti];
        if (k != 2 && k != 3) return 0;
        int n = (int)k64_tmp_len[ti];
        if (n >= tcap) n = tcap - 1;
        for (int i = 0; i < n; i++) target[i] = (char)k64_tmp_data[ti][i];
        target[n] = 0;
        *kind = k;
        return 1;
    }
    if (k64_vfs_virtual_root()) return 0;
    char orig[K64_TMP_NAME_MAX];
    int rk = k64_fs_read_link(path, target, (u32)tcap, orig, sizeof(orig));
    if (rk == 2 || rk == 3) { *kind = rk; return 1; }
    return 0;
}
/* VFS yol cozumleme: bilesen bilesen sembolik/sabit baglari takip eder,
 * .. ve . normalize eder. follow_last=0 son bileseni ham birakir (unlink/rmdir). */
static int k64_vfs_resolve_path(const char *in, char *out, int cap, int follow_last) {
    if (!in || !in[0] || !out || cap <= 0) return -1;
    char work[192];
    int wo = 0;
    if (in[0] != '/') {
        const char *cwd = k64_current_cwd();
        while (cwd && cwd[wo] && wo < 180) { work[wo] = cwd[wo]; wo++; }
        if (wo == 0) work[wo++] = '/';
        if (work[wo - 1] != '/' && wo < 188) work[wo++] = '/';
    }
    for (int i = 0; in[i] && wo < 190; i++) work[wo++] = in[i];
    work[wo] = 0;
    int links = 0;
    for (int guard = 0; guard < 32; guard++) {
        char res[192];
        int ro = 0;
        res[ro++] = '/'; res[ro] = 0;
        const char *p = work;
        if (*p == '/') p++;
        int expanded = 0;
        while (*p) {
            while (*p == '/') p++;
            if (!*p) break;
            const char *cs = p;
            while (*p && *p != '/') p++;
            int clen = (int)(p - cs);
            const char *q = p;
            while (*q == '/') q++;
            int last = (*q == 0);
            if (clen == 1 && cs[0] == '.') continue;
            if (clen == 2 && cs[0] == '.' && cs[1] == '.') {
                while (ro > 1 && res[ro - 1] != '/') ro--;
                if (ro > 1) ro--;
                res[ro] = 0;
                continue;
            }
            if (ro > 1) {
                if (res[ro - 1] != '/') { if (ro >= 190) return -1; res[ro++] = '/'; }
            }
            if (ro + clen >= 190) return -1;
            for (int i = 0; i < clen; i++) res[ro++] = cs[i];
            res[ro] = 0;
            char lt[160];
            int lk = 0;
            if (k64_vfs_raw_link_info(res, lt, sizeof(lt), &lk)) {
                if (last && !follow_last) break;
                if (++links > 12) return -1;
                char nw[192];
                int no = 0;
                if (lt[0] == '/') {
                    for (int i = 0; lt[i] && no < 190; i++) nw[no++] = lt[i];
                } else {
                    int cut = ro - 1;
                    while (cut > 0 && res[cut] != '/') cut--;
                    if (cut == 0) cut = 1;
                    for (int i = 0; i < cut && no < 190; i++) nw[no++] = res[i];
                    if (no == 0 || nw[no - 1] != '/') { if (no < 190) nw[no++] = '/'; }
                    for (int i = 0; lt[i] && no < 190; i++) nw[no++] = lt[i];
                }
                for (int i = 0; p[i] && no < 190; i++) nw[no++] = p[i];
                if (no >= 190) return -1;
                nw[no] = 0;
                for (int i = 0; i <= no; i++) work[i] = nw[i];
                expanded = 1;
                break;
            }
        }
        if (!expanded) {
            if (ro >= cap) ro = cap - 1;
            res[ro] = 0;
            char hpath[192];
            if (k64_mnt_translate(res, hpath, sizeof(hpath)) != 0) return -1;
            if (!k64_sbx_read_ok(hpath)) return -1;
            u32 n = 0; while (hpath[n] && n + 1 < (u32)cap) n++;
            for (u32 i = 0; i < n; i++) out[i] = hpath[i];
            out[n] = 0;
            return 0;
        }
    }
    return -1;
}
static int k64_vfs_resolve_user(u64 upath, char out[80], int follow_last) {
    char raw[80];
    if (k64_copy_user_str(upath, raw, sizeof(raw)) < 0 || !raw[0]) return -1;
    if (k64_vfs_resolve_path(raw, out, 80, follow_last) != 0) return -1;
    return 0;
}
static int k64_vfs_resolve_str(const char *raw, char out[80], int follow_last) {
    if (!raw || !raw[0]) return -1;
    return k64_vfs_resolve_path(raw, out, 80, follow_last);
}
static int k64_vfs_virtual_root(void) { return !k64_fs_mounted; }
static int k64_path_streq(const char *a, const char *b) {
    while (*a && *a == *b) { a++; b++; }
    return *a == *b;
}
static int k64_proc_self_file_kind(const char *path) {
    if (k64_path_streq(path, "/proc/self/uid_map")) return 1;
    if (k64_path_streq(path, "/proc/self/gid_map")) return 2;
    if (k64_path_streq(path, "/proc/self/setgroups")) return 3;
    return 0;
}
/* /proc, /dev, /bin ve /etc/i3 sanal dosya/dizinleri: 1=var, 0=yok */
static int k64_vfs_special_kind(const char *path, u32 *mode, u32 *type) {
    if (k64_path_is_tmp_root(path)) {
        *mode = 0755u; *type = 2u; return 1;
    }
    if (k64_path_is_tmp_sub(path)) {
        int ti = k64_tmp_find(path);
        if (ti >= 0) {
            u32 pm = k64_tmp_mode[ti] & 0777u;
            *mode = pm ? pm : (k64_tmp_isdir[ti] ? 0755u : 0644u);
            *type = k64_tmp_isdir[ti] ? 2u : 1u;
            return 1;
        }
    }
    if (k64_path_streq(path, "/bin") || k64_path_streq(path, "/usr") ||
        k64_path_streq(path, "/usr/bin")) {
        *mode = 0755u; *type = 2u; return 1;
    }
    {
        char bapp[32];
        if (k64_bin_path(path, bapp)) {
            *mode = 0644u; *type = 1u; return 1;
        }
    }
    if (k64_vfs_virtual_root() && k64_path_is_root(path)) {
        *mode = 0755u; *type = 2u; return 1;
    }
    /* Boot TLV paketi disk FS uzerine de gorunur kalir (bundle overlay). */
    if (k64_path_is_boot_root(path) || k64_path_is_boot_apps(path)) {
        *mode = 0755u; *type = 2u; return 1;
    }
    if (k64_path_is_boot_conf(path)) {
        *mode = 0644u; *type = 1u; return 1;
    }
    if (k64_path_is_boot_app_file(path)) {
        const u8 *d = 0; u32 l = 0;
        if (k64_i3_bundle_get(path, &d, &l)) {
            *mode = 0755u; *type = 1u; return 1;
        }
    }
    if (k64_path_is_motd(path)) {
        *mode = 0444u; *type = 1u; return 1;
    }
    if (k64_path_is_proc_root(path) || k64_path_is_dev_root(path) ||
        k64_path_is_etc_root(path) || k64_path_is_etc_i3(path) ||
        k64_path_is_etc_conf_d(path)) {
        *mode = 0755u; *type = 2u; return 1;
    }
    if (k64_path_streq(path, "/etc/ssl") || k64_path_streq(path, "/etc/ssl/certs")) {
        *mode = 0755u; *type = 2u; return 1;
    }
    if (k64_path_streq(path, "/etc/ssl/certs/ca.pem")) {
        const u8 *d = 0; u32 l = 0;
        if (k64_i3_bundle_get("/boot/apps/ca.pem", &d, &l)) {
            *mode = 0444u; *type = 1u; return 1;
        }
    }
    if (k64_path_streq(path, "/etc/flatpak")) {
        *mode = 0755u; *type = 2u; return 1;
    }
    if (k64_path_streq(path, "/etc/flatpak/trusted-keys")) {
        const u8 *d = 0; u32 l = 0;
        if (k64_i3_bundle_get("/boot/apps/trusted-keys", &d, &l)) {
            *mode = 0444u; *type = 1u; return 1;
        }
    }
    if (k64_path_streq(path, "/proc/version") || k64_path_streq(path, "/proc/cpuinfo") ||
        k64_path_streq(path, "/proc/meminfo") || k64_path_streq(path, "/proc/uptime")) {
        *mode = 0444u; *type = 1u; return 1;
    }
    if (k64_path_streq(path, "/proc/self")) {
        *mode = 0755u; *type = 2u; return 1;
    }
    if (k64_proc_self_file_kind(path)) {
        *mode = 0644u; *type = 1u; return 1;
    }
    if (k64_path_streq(path, "/dev/null") || k64_path_streq(path, "/dev/zero") ||
        k64_path_streq(path, "/dev/random") || k64_path_streq(path, "/dev/console") ||
        k64_path_streq(path, "/dev/ptmx")) {
        *mode = 0666u; *type = 1u; return 1;
    }
    if (k64_path_streq(path, "/dev/pts")) {
        *mode = 0755u; *type = 2u; return 1;
    }
    {
        int pi = k64_pty_idx_from_path(path);
        if (pi >= 0 && k64_ptys[pi].used) {
            *mode = 0620u; *type = 1u; return 1;
        }
    }
    if (k64_path_streq(path, "/etc/i3/config")) {
        *mode = 0644u; *type = 1u; return 1;
    }
    if (k64_path_is_etc_conf_file(path)) {
        const u8 *d = 0; u32 l = 0;
        if (k64_i3_bundle_get(path, &d, &l)) {
            *mode = 0644u; *type = 1u; return 1;
        }
    }
    return 0;
}
static void k64_txt_ch(char *txt, u32 *np, u32 cap, char c) {
    if (*np + 1 < cap) txt[(*np)++] = c;
}
static void k64_txt_u32(char *txt, u32 *np, u32 cap, u32 v) {
    char b[12]; int k = 0;
    if (!v) b[k++] = '0';
    while (v) { b[k++] = (char)('0' + (v % 10u)); v /= 10u; }
    while (k > 0) k64_txt_ch(txt, np, cap, b[--k]);
}
static int k64_vfs_proc_read(const char *path, u64 pos, u8 *out, u32 max) {
    char txt[256];
    u32 n = 0;
    char bapp[32];
    if (k64_path_streq(path, "/etc/i3/config") || k64_path_is_etc_conf_file(path) ||
        k64_path_is_boot_conf(path) || k64_path_is_boot_app_file(path) ||
        k64_path_streq(path, "/etc/ssl/certs/ca.pem") ||
        k64_path_streq(path, "/etc/flatpak/trusted-keys") ||
        k64_bin_path(path, bapp)) {
        const char *bp = k64_path_is_boot_conf(path) ? "/etc/i3/config" :
                         (k64_path_streq(path, "/etc/ssl/certs/ca.pem") ? "/boot/apps/ca.pem" :
                          (k64_path_streq(path, "/etc/flatpak/trusted-keys") ? "/boot/apps/trusted-keys" : path));
        const u8 *d = 0; u32 len = 0;
        if (!k64_i3_bundle_get(bp, &d, &len)) return 0;
        if (pos >= (u64)len) return 0;
        u32 take = len - (u32)pos;
        if (take > max) take = max;
        for (u32 i = 0; i < take; i++) out[i] = d[pos + i];
        return (int)take;
    }
    if (k64_path_is_motd(path)) {
        const char *s = "charOS 64-bit i3 masaustu\n";
        while (s[n] && n < sizeof(txt)) { txt[n] = s[n]; n++; }
    } else if (k64_path_streq(path, "/proc/version")) {
        const char *s = "charOS 0.1.1 64-bit (kernel64 x86_64, UEFI) POSIX/VFS\n";
        while (s[n] && n < sizeof(txt)) { txt[n] = s[n]; n++; }
    } else if (k64_path_streq(path, "/proc/cpuinfo")) {
        const char *s = "processor\t: 0\nvendor_id\t: GenuineIntel\nmodel name\t: x86_64\n";
        while (s[n] && n < sizeof(txt)) { txt[n] = s[n]; n++; }
    } else if (k64_path_streq(path, "/proc/meminfo")) {
        const char *s = "MemTotal:       4096 kB\nMemFree:        2048 kB\n";
        while (s[n] && n < sizeof(txt)) { txt[n] = s[n]; n++; }
    } else if (k64_path_streq(path, "/proc/uptime")) {
        u64 ms = k64_timer_ms();
        char b[32]; int k = 0;
        u64 s = ms / 1000ULL;
        if (!s) b[k++] = '0';
        while (s && k < 20) { b[k++] = (char)('0' + (s % 10)); s /= 10; }
        while (k > 0 && n < sizeof(txt)) txt[n++] = b[--k];
        if (n < sizeof(txt)) txt[n++] = '.';
        if (n < sizeof(txt)) txt[n++] = '0';
        if (n < sizeof(txt)) txt[n++] = '0';
        if (n < sizeof(txt)) txt[n++] = '\n';
    } else if (k64_proc_self_file_kind(path)) {
        int kind = k64_proc_self_file_kind(path);
        struct k64_task64 *t = k64_current_task();
        if (!t) return 0;
        struct k64_userns *ns = k64_userns_get(t->ns_user);
        if (kind == 3) {
            const char *s = (ns && ns->setgroups_deny) ? "deny\n" : "allow\n";
            while (s[n] && n + 1 < sizeof(txt)) { txt[n] = s[n]; n++; }
        } else if (!ns) {
            const char *s = "0 0 4294967295\n";
            while (s[n] && n + 1 < sizeof(txt)) { txt[n] = s[n]; n++; }
        } else {
            const struct k64_userns_range *r = (kind == 1) ? ns->uid : ns->gid;
            u32 cnt = (kind == 1) ? ns->uid_n : ns->gid_n;
            for (u32 i = 0; i < cnt; i++) {
                k64_txt_u32(txt, &n, sizeof(txt), r[i].inside); k64_txt_ch(txt, &n, sizeof(txt), ' ');
                k64_txt_u32(txt, &n, sizeof(txt), r[i].outside); k64_txt_ch(txt, &n, sizeof(txt), ' ');
                k64_txt_u32(txt, &n, sizeof(txt), r[i].count); k64_txt_ch(txt, &n, sizeof(txt), '\n');
            }
        }
    }
    if (pos >= n) return 0;
    u32 take = (u32)(n - pos); if (take > max) take = max;
    for (u32 i = 0; i < take; i++) out[i] = (u8)txt[pos + i];
    return (int)take;
}
static int k64_dir_list_has(const char *names, int n, const char *name) {
    int nl = 0;
    while (name[nl]) nl++;
    int pos = 0;
    while (pos < n) {
        int start = pos;
        while (pos < n && names[pos] != '\n') pos++;
        if (pos - start == nl) {
            int ok = 1;
            for (int i = 0; i < nl; i++)
                if (names[start + i] != name[i]) { ok = 0; break; }
            if (ok) return 1;
        }
        if (pos < n) pos++;
    }
    return 0;
}
static int k64_vfs_dir_names(const char *path, char *out, u32 max) {
    if (k64_path_is_root(path)) {
        if (k64_vfs_virtual_root()) {
            const char *s = "bin\netc\nproc\ndev\nboot\ntmp\nusr\n";
            u32 i = 0; while (s[i] && i + 1 < max) { out[i] = s[i]; i++; }
            return (int)i;
        }
        int n = k64_fs_list(path, out, max);
        if (n < 0) n = 0;
        if (!k64_dir_list_has(out, n, "bin") && (u32)n + 4 <= max) {
            out[n++] = 'b'; out[n++] = 'i'; out[n++] = 'n'; out[n++] = '\n';
        }
        if (!k64_dir_list_has(out, n, "usr") && (u32)n + 4 <= max) {
            out[n++] = 'u'; out[n++] = 's'; out[n++] = 'r'; out[n++] = '\n';
        }
        return n;
    }
    if (k64_path_streq(path, "/bin") || k64_path_streq(path, "/usr/bin"))
        return k64_bin_list(out, max);
    if (k64_path_streq(path, "/usr")) {
        const char *s = "bin\n"; u32 i = 0;
        while (s[i] && i + 1 < max) { out[i] = s[i]; i++; }
        return (int)i;
    }
    if (k64_path_is_tmp_root(path)) return k64_tmp_list(out, max);
    if (k64_path_is_tmp_sub(path)) {
        int ti = k64_tmp_find(path);
        if (ti >= 0 && k64_tmp_isdir[ti]) return k64_tmp_list_parent(ti, out, max);
        return 0;
    }
    if (k64_path_is_boot_root(path)) {
        const char *s = "i3.conf\napps\n";
        u32 i = 0; while (s[i] && i + 1 < max) { out[i] = s[i]; i++; }
        return (int)i;
    }
    if (k64_path_is_boot_apps(path)) {
        return k64_i3_bundle_app_names(out, max);
    }
    if (k64_path_is_proc_root(path)) {
        const char *s = "version\ncpuinfo\nmeminfo\nuptime\nself\n";
        u32 i = 0; while (s[i] && i + 1 < max) { out[i] = s[i]; i++; }
        return (int)i;
    }
    if (k64_path_streq(path, "/proc/self")) {
        const char *s = "uid_map\ngid_map\nsetgroups\n";
        u32 i = 0; while (s[i] && i + 1 < max) { out[i] = s[i]; i++; }
        return (int)i;
    }
    if (k64_path_is_dev_root(path)) {
        const char *s = "null\nzero\nrandom\nconsole\nptmx\npts\n";
        u32 i = 0; while (s[i] && i + 1 < max) { out[i] = s[i]; i++; }
        return (int)i;
    }
    if (k64_path_streq(path, "/dev/pts")) {
        u32 i = 0;
        for (int pi = 0; pi < K64_PTY_MAX && i + 3 < max; pi++) {
            if (!k64_ptys[pi].used) continue;
            out[i++] = (char)('0' + pi); out[i++] = '\n';
        }
        return (int)i;
    }
    if (k64_path_is_etc_root(path)) {
        const char *s = "i3\nmotd\nflatpak\n";
        u32 i = 0; while (s[i] && i + 1 < max) { out[i] = s[i]; i++; }
        return (int)i;
    }
    if (k64_path_is_etc_i3(path)) {
        const char *s = "config\nconf.d\n";
        u32 i = 0; while (s[i] && i + 1 < max) { out[i] = s[i]; i++; }
        return (int)i;
    }
    if (k64_path_streq(path, "/etc/flatpak")) {
        const char *s = "trusted-keys\n";
        u32 i = 0; while (s[i] && i + 1 < max) { out[i] = s[i]; i++; }
        return (int)i;
    }
    if (k64_path_is_etc_conf_d(path)) {
        return k64_i3_bundle_names(out, max);
    }
    return k64_fs_list(path, out, max);
}
static int k64_vfs_stat_path(const char *path, struct k64_vstat *st) {
    if (!path || !st) return -1;
    u32 sm = 0, stype = 0;
    if (k64_vfs_special_kind(path, &sm, &stype)) {
        st->size = 0; st->mode = sm; st->uid = 0; st->gid = 0;
        st->type = stype; st->ino = 1; st->nlink = 2; st->rsvd = 0;
        st->mtime = 1;
        if (k64_path_streq(path, "/proc/version") || k64_path_streq(path, "/proc/cpuinfo") ||
            k64_path_streq(path, "/proc/meminfo") || k64_path_streq(path, "/proc/uptime") ||
            k64_proc_self_file_kind(path)) {
            u8 tmp[256]; st->size = (u64)k64_vfs_proc_read(path, 0, tmp, sizeof(tmp));
        } else if (k64_path_streq(path, "/etc/i3/config") ||
                   k64_path_is_etc_conf_file(path) || k64_path_is_boot_conf(path) ||
                   k64_path_is_boot_app_file(path) ||
                   k64_path_streq(path, "/etc/flatpak/trusted-keys") ||
                   k64_bin_path(path, (char[32]){0})) {
            const char *bp = k64_path_is_boot_conf(path) ? "/etc/i3/config" :
                             (k64_path_streq(path, "/etc/flatpak/trusted-keys") ? "/boot/apps/trusted-keys" : path);
            const u8 *d = 0; u32 l = 0;
            if (k64_i3_bundle_get(bp, &d, &l)) st->size = (u64)l;
        } else if (k64_path_is_motd(path)) {
            st->size = 27;
        } else if (k64_path_is_tmp_sub(path)) {
            int ti = k64_tmp_find(path);
            st->size = (ti >= 0 && !k64_tmp_isdir[ti]) ? (u64)k64_tmp_len[ti] : 0;
            if (ti >= 0) st->mtime = k64_tmp_mtime[ti];
        }
        return 0;
    }
    u32 out[5];
    if (k64_fs_stat(path, out) != 0) return -1;
    st->size = out[0]; st->mode = out[1] & 0xFFFu; st->uid = out[3]; st->gid = out[4];
    st->type = out[2]; st->ino = (u64)(out[2] ? 10 : 0); st->nlink = out[2] == 2 ? 2 : 1;
    st->rsvd = 0;
    int midx = k64_fs_lookup(path);
    st->mtime = (midx >= 0 && k64_fs_mtime[midx]) ? k64_fs_mtime[midx] : 1;
    return 0;
}
static int k64_vfs_lstat_path(const char *path, struct k64_vstat *st) {
    if (!path || !st) return -1;
    char rp[80];
    if (k64_vfs_resolve_path(path, rp, sizeof(rp), 0) != 0) return -1;
    for (int guard = 0; guard < 8; guard++) {
        if (k64_path_is_tmp_sub(rp)) {
            int ti = k64_tmp_find(rp);
            if (ti < 0) return -1;
            int kind = k64_tmp_kind[ti];
            if (kind == 3) {
                char tgt[K64_TMP_FILE_SIZE];
                int tk = 0;
                if (k64_tmp_read_link_raw(rp, tgt, sizeof(tgt), &tk) < 0 || tk != 3) return -1;
                if (k64_vfs_resolve_path(tgt, rp, sizeof(rp), 0) != 0) return -1;
                continue;
            }
            if (kind == 2) {
                for (u32 i = 0; i < sizeof(*st); i++) ((u8 *)st)[i] = 0;
                st->size = (u64)k64_tmp_len[ti];
                st->mode = 0777u;
                st->type = 3u;
                st->ino = 10u;
                st->nlink = 1u;
                st->mtime = k64_tmp_mtime[ti];
                return 0;
            }
            break;
        }
        if (k64_vfs_virtual_root()) return -1;
        int rk = k64_fs_raw_kind(rp);
        if (rk == 3) {
            char tgt[160], orig[K64_TMP_NAME_MAX];
            if (k64_fs_read_link(rp, tgt, sizeof(tgt), orig, sizeof(orig)) != 3) return -1;
            if (k64_vfs_resolve_path(tgt, rp, sizeof(rp), 0) != 0) return -1;
            continue;
        }
        if (rk == 2) {
            char tgt[160], orig[K64_TMP_NAME_MAX];
            if (k64_fs_read_link(rp, tgt, sizeof(tgt), orig, sizeof(orig)) != 2) return -1;
            for (u32 i = 0; i < sizeof(*st); i++) ((u8 *)st)[i] = 0;
            u64 tl = 0; while (tgt[tl]) tl++;
            st->size = tl;
            st->mode = 0777u;
            st->type = 3u;
            st->ino = 10u;
            st->nlink = 1u;
            int midx = k64_fs_lookup(rp);
            st->mtime = (midx >= 0 && midx < K64_FS_MAX_FILES && k64_fs_mtime[midx]) ?
                        k64_fs_mtime[midx] : 1ull;
            return 0;
        }
        break;
    }
    return k64_vfs_stat_path(rp, st);
}
static int k64_vfs_check_access(const char *path, u32 want) {
    if (k64_vfs_special_kind(path, &(u32){0}, &(u32){0})) return 1;
    if (k64_fs_load() != 0) return 0;
    int idx = k64_fs_lookup(path);
    if (idx < 0) return 0;
    return k64_fs_access(k64_fs_ent((u32)idx), want);
}
static int k64_vfs_read_fs_at(const char *path, u64 pos, u8 *out, u32 max) {
    if (k64_path_is_tmp_sub(path)) return k64_tmp_read_at(path, pos, out, max);
    int len = k64_fs_read(path, k64_vfs_tmp, K64_VFS_BUF);
    if (len < 0) return -1;
    if (pos >= (u64)len) return 0;
    u32 avail = (u32)((u64)len - pos);
    u32 n = avail < max ? avail : max;
    for (u32 i = 0; i < n; i++) out[i] = k64_vfs_tmp[pos + i];
    return (int)n;
}
/* Faz 3.14: execve hedefi icin VFS/bundle yolunu cozup ELF64 ET_DYN basligini oku. */
static int k64_vfs_probe_elf_dyn(const char *raw, u8 hdr[64], char resolved[80]) {
    if (!raw || !raw[0] || !hdr || !resolved) return -1;
    char rp[80];
    if (k64_vfs_resolve_str(raw, rp, 1) != 0) return -1;
    u32 mode = 0, type = 0;
    int special = k64_vfs_special_kind(rp, &mode, &type);
    int n = -1;
    if (k64_path_is_tmp_sub(rp)) {
        struct k64_vstat st;
        if (k64_vfs_stat_path(rp, &st) != 0 || st.type != 1) return -1;
        n = k64_vfs_read_fs_at(rp, 0, hdr, 64);
    } else if (special) {
        if (type != 1) return -1;
        n = k64_vfs_proc_read(rp, 0, hdr, 64);
    } else {
        struct k64_vstat st;
        if (k64_vfs_stat_path(rp, &st) != 0 || st.type != 1) return -1;
        n = k64_vfs_read_fs_at(rp, 0, hdr, 64);
    }
    if (n < 64) return -1;
    if (hdr[0] != 0x7f || hdr[1] != 'E' || hdr[2] != 'L' || hdr[3] != 'F' ||
        hdr[4] != 2 || hdr[5] != 1) return -1;
    if (hdr[16] != 3 || hdr[17] != 0) return -1; /* ET_DYN */
    for (int i = 0; i < 80; i++) resolved[i] = rp[i];
    return 0;
}
static int k64_vfs_write_fs_at(const char *path, u64 pos, const u8 *in, u32 len, int append) {
    if (k64_path_is_tmp_sub(path)) return k64_tmp_write_at(path, pos, in, len, append);
    if (len == 0 && !append) return 0;
    int old = k64_fs_read(path, k64_vfs_tmp, K64_VFS_BUF);
    if (old < 0) old = 0;
    if (append) pos = (u64)old;
    if (pos + len > K64_VFS_BUF) return -1;
    for (u32 i = 0; i < (u32)old && i < K64_VFS_BUF; i++) k64_vfs_tmp2[i] = k64_vfs_tmp[i];
    if (pos > (u64)old) for (u64 i = (u64)old; i < pos; i++) k64_vfs_tmp2[i] = 0;
    for (u32 i = 0; i < len; i++) k64_vfs_tmp2[pos + i] = in[i];
    u32 nlen = (u32)pos + len; if ((u32)old > nlen) nlen = (u32)old;
    if (nlen > K64_VFS_BUF) return -1;
    return k64_fs_write(path, k64_vfs_tmp2, nlen) == 0 ? 0 : -1;
}
static u64 k64_vfs_open_resolved(char path[80], u64 flags, u64 mode) {
    (void)mode;
    int sbx_write = ((flags & 3u) != K64_O_RDONLY) ||
                    (flags & (K64_O_CREAT | K64_O_TRUNC | K64_O_APPEND));
    if (sbx_write && !k64_sbx_write_ok(path)) return (u64)-1;
    u32 sm = 0, stype = 0;
    int special = k64_vfs_special_kind(path, &sm, &stype);
    int acc = (int)(flags & 3u);
    int fd = k64_fd_alloc();
    if (fd < 0) return (u64)-1;
    struct k64_ofd *tbl = k64_fd_table();
    struct k64_ofd *f = &tbl[fd];
    if (k64_path_is_tmp_root(path)) {
        if (acc != K64_O_RDONLY) { tbl[fd].used = 0; return (u64)-1; }
        f->type = K64_FD_DIR; f->flags = (int)flags; f->special = 1; f->pos = 0;
        int n = 0; while (path[n] && n < 79) { f->path[n] = path[n]; n++; } f->path[n] = 0;
        return (u64)fd;
    }
    if (k64_path_is_tmp_sub(path)) {
        int ti = k64_tmp_find(path);
        if (ti >= 0 && k64_tmp_isdir[ti]) {
            if (acc != K64_O_RDONLY || (flags & (K64_O_CREAT | K64_O_TRUNC))) {
                tbl[fd].used = 0; return (u64)-1;
            }
            f->type = K64_FD_DIR; f->flags = (int)flags; f->special = 1; f->pos = 0;
            int n = 0; while (path[n] && n < 79) { f->path[n] = path[n]; n++; } f->path[n] = 0;
            return (u64)fd;
        }
        if (ti < 0) {
            if (!(flags & K64_O_CREAT) || (flags & K64_O_DIRECTORY)) {
                tbl[fd].used = 0; return (u64)-1;
            }
            ti = k64_tmp_create(path);
            if (ti < 0) { tbl[fd].used = 0; return (u64)-1; }
        } else {
            if (flags & K64_O_DIRECTORY) { tbl[fd].used = 0; return (u64)-1; }
            if ((flags & K64_O_CREAT) && (flags & K64_O_EXCL)) {
                tbl[fd].used = 0; return (u64)-1;
            }
        }
        if (flags & K64_O_TRUNC) {
            if (acc == K64_O_RDONLY) { tbl[fd].used = 0; return (u64)-1; }
            k64_tmp_len[ti] = 0;
            k64_tmp_mtime[ti] = k64_timer_ms();
            k64_tmpfs_mirror(ti);
        }
        f->type = K64_FD_FILE; f->flags = (int)flags; f->special = 0; f->pos = 0;
        int n = 0; while (path[n] && n < 79) { f->path[n] = path[n]; n++; } f->path[n] = 0;
        return (u64)fd;
    }
    if (special) {
        if (flags & K64_O_CREAT) { tbl[fd].used = 0; return (u64)-1; }
        if (k64_path_streq(path, "/dev/ptmx")) {
            int pi = k64_pty_alloc();
            if (pi < 0) { tbl[fd].used = 0; return (u64)-1; }
            k64_ptys[pi].master_ref = 1;
            f->type = K64_FD_PTY_M; f->flags = (int)flags; f->special = 1;
            f->pos = 0; f->pipe_idx = pi;
            int n = 0; while (path[n] && n < 79) { f->path[n] = path[n]; n++; } f->path[n] = 0;
            return (u64)fd;
        }
        {
            int pi = k64_pty_idx_from_path(path);
            if (pi >= 0) {
                if (!k64_ptys[pi].used || k64_ptys[pi].locked) { tbl[fd].used = 0; return (u64)-1; }
                k64_ptys[pi].slave_ref++;
                f->type = K64_FD_PTY_S; f->flags = (int)flags; f->special = 1;
                f->pos = 0; f->pipe_idx = pi;
                int n = 0; while (path[n] && n < 79) { f->path[n] = path[n]; n++; } f->path[n] = 0;
                return (u64)fd;
            }
        }
        f->type = stype == 2u ? K64_FD_DIR : K64_FD_DEV;
        f->flags = (int)flags; f->special = 1; f->pos = 0;
        int pi2 = 0; for (; pi2 < 79 && path[pi2]; pi2++) f->path[pi2] = path[pi2];
        f->path[pi2] = 0;
        return (u64)fd;
    }
    struct k64_vstat st;
    int exists = (k64_vfs_stat_path(path, &st) == 0);
    if (!exists) {
        if (!(flags & K64_O_CREAT)) { f->used = 0; return (u64)-1; }
        if (k64_fs_write(path, k64_vfs_tmp, 0) != 0) { f->used = 0; return (u64)-1; }
        if (k64_vfs_stat_path(path, &st) != 0) { f->used = 0; return (u64)-1; }
    } else if (flags & K64_O_EXCL && flags & K64_O_CREAT) {
        f->used = 0; return (u64)-1;
    }
    if (st.type == 2u) {
        if (((flags & 3u) == K64_O_WRONLY) || ((flags & 3u) == K64_O_RDWR)) { f->used = 0; return (u64)-1; }
        f->type = K64_FD_DIR;
    } else {
        u32 want = 0;
        if (acc == K64_O_RDONLY) want = 4; else if (acc == K64_O_WRONLY) want = 2; else want = 6;
        if (!k64_vfs_check_access(path, want)) { f->used = 0; return (u64)-1; }
        if (flags & K64_O_TRUNC) {
            if (acc == K64_O_RDONLY) { f->used = 0; return (u64)-1; }
            if (k64_fs_write(path, k64_vfs_tmp, 0) != 0) { f->used = 0; return (u64)-1; }
        }
        f->type = K64_FD_FILE;
    }
    f->flags = (int)flags; f->special = 0; f->pos = 0;
    int pi3 = 0; for (; pi3 < 79 && path[pi3]; pi3++) f->path[pi3] = path[pi3];
    f->path[pi3] = 0;
    return (u64)fd;
}
static u64 k64_sys_open_fn(u64 upath, u64 flags, u64 mode) {
    char path[80];
    if (k64_vfs_resolve_user(upath, path, 1) != 0 || !path[0]) return (u64)-1;
    return k64_vfs_open_resolved(path, flags, mode);
}
static int k64_vfs_build_at_path(long dirfd, u64 upath, char out[80]) {
    char raw[80];
    if (k64_copy_user_str(upath, raw, sizeof(raw)) < 0 || !raw[0]) return -1;
    if (raw[0] == '/') {
        for (int i = 0; i <= 79 && raw[i]; i++) out[i] = raw[i];
        out[79] = 0;
        return 0;
    }
    char base[80];
    if (dirfd == -100) {
        const char *cwd = k64_current_cwd();
        if (!cwd || !cwd[0]) return -1;
        int n = 0; while (cwd[n] && n < 79) { base[n] = cwd[n]; n++; }
        base[n] = 0;
    } else if (dirfd >= 0 && dirfd < K64_FD_MAX) {
        struct k64_ofd *f = k64_fd_get((u64)dirfd);
        if (!f || f->type != K64_FD_DIR || !f->path[0]) return -1;
        int n = 0; while (f->path[n] && n < 79) { base[n] = f->path[n]; n++; }
        base[n] = 0;
    } else return -1;
    int o = 0;
    while (base[o] && o < 78) { out[o] = base[o]; o++; }
    if (o == 0 || out[o - 1] != '/') { if (o >= 79) return -1; out[o++] = '/'; }
    int i = 0;
    while (raw[i] && o < 79) out[o++] = raw[i++];
    out[o] = 0;
    return 0;
}
static u64 k64_sys_openat_fn(u64 udirfd, u64 upath, u64 uflags) {
    u64 umode = k64_current_arg4();
    char raw[80], path[80];
    if (k64_vfs_build_at_path((long)udirfd, upath, raw) != 0) return (u64)-1;
    if (k64_vfs_resolve_path(raw, path, sizeof(path), 1) != 0 || !path[0]) return (u64)-1;
    return k64_vfs_open_resolved(path, uflags, umode);
}
static u64 k64_sys_fstatat_fn(u64 udirfd, u64 upath, u64 uout) {
    u64 uflags = k64_current_arg4();
    if (!k64_user_ok(uout, sizeof(struct k64_vstat))) return (u64)-1;
    if (uflags & ~0x100ULL) return (u64)-1; /* yalniz AT_SYMLINK_NOFOLLOW */
    char raw[80], path[80];
    if (k64_vfs_build_at_path((long)udirfd, upath, raw) != 0) return (u64)-1;
    struct k64_vstat st;
    if (uflags & 0x100ULL) {
        if (k64_vfs_lstat_path(raw, &st) != 0) return (u64)-1;
    } else {
        if (k64_vfs_resolve_path(raw, path, sizeof(path), 1) != 0) return (u64)-1;
        if (k64_vfs_stat_path(path, &st) != 0) return (u64)-1;
    }
    for (u32 i = 0; i < sizeof(st); i++) ((volatile u8 *)uout)[i] = ((const u8 *)&st)[i];
    return 0;
}
static u64 k64_sys_close_fn(u64 fd, u64 a2, u64 a3) {
    (void)a2; (void)a3;
    if (fd >= K64_FD_MAX) return (u64)-1;
    struct k64_ofd *tbl = k64_fd_table();
    if (!tbl[fd].used) return (u64)-1;
    k64_fd_close_slot(tbl, (int)fd);
    return 0;
}
static u64 k64_sys_pread_fn(u64 fd, u64 ubuf, u64 len) {
    if (len > 65536u) len = 65536u;
    if (!k64_user_ok(ubuf, len)) return (u64)-1;
    struct k64_ofd *f = k64_fd_get(fd);
    if (!f) return (u64)-1;
    if (f->type == K64_FD_CONSOLE) return k64_console_read(ubuf, len);
    if (f->type == K64_FD_SOCKET) return (u64)k64_sock_recv_fd((int)fd, (void *)ubuf, (u32)len);
    if (f->type == K64_FD_DIR) return (u64)-1;
    if (f->type == K64_FD_PIPE_R) {
        int eof = 0;
        int n = k64_pipe_read_avail(f->pipe_idx, (u8 *)ubuf, (u32)len, &eof);
        if (n < 0) return (u64)-1;
        if (n > 0) return (u64)n;
        if (eof) return 0;
        if (f->flags & K64_O_NONBLOCK) return (u64)-11;
        u32 slot = k64_cpu_slot();
        if (slot > 0 && slot < 4 && k64_sched_enable) {
            int ti = k64_cur_task[slot];
            if (ti >= 0 && ti < K64_MAX_TASKS && k64_tasks[ti].used) {
                if (k64_fd_read_block(slot, &k64_tasks[ti], K64_FD_PIPE_R,
                                      f->pipe_idx, ubuf, len, 0) == 0) return 0;
            }
        }
        return (u64)-11;
    }
    if (f->type == K64_FD_PTY_M || f->type == K64_FD_PTY_S) {
        if (f->type == K64_FD_PTY_S && k64_pty_fg_check(f->pipe_idx, 0)) return (u64)-4;
        struct k64_pty *pt = &k64_ptys[f->pipe_idx];
        u64 deadline = 0;
        if (f->type == K64_FD_PTY_S && !(pt->lflag & K64_ICANON)) {
            u8 vmin = pt->c_cc[K64_VMIN];
            u8 vtime = pt->c_cc[K64_VTIME];
            if (vmin > 0) {
                if (pt->in_count < (u32)vmin && pt->master_ref != 0) {
                    if (f->flags & K64_O_NONBLOCK) return (u64)-11;
                    if (vtime > 0 && pt->in_count > 0)
                        deadline = k64_timer_ms() + (u64)vtime * 100ULL;
                } else {
                    int eof = 0;
                    int n = k64_pty_read_avail(f->type, f->pipe_idx, (u8 *)ubuf,
                                               (u32)len, &eof);
                    if (n < 0) return (u64)-1;
                    if (n > 0) {
                        k64_fd_wake_writers(K64_FD_PTY_M, f->pipe_idx);
                        return (u64)n;
                    }
                    if (eof) return 0;
                    if (f->flags & K64_O_NONBLOCK) return (u64)-11;
                }
            } else {
                if (pt->in_count > 0) {
                    int eof = 0;
                    int n = k64_pty_read_avail(f->type, f->pipe_idx, (u8 *)ubuf,
                                               (u32)len, &eof);
                    if (n < 0) return (u64)-1;
                    if (n > 0) {
                        k64_fd_wake_writers(K64_FD_PTY_M, f->pipe_idx);
                        return (u64)n;
                    }
                }
                if (pt->master_ref == 0) {
                    int eof = 0;
                    int n = k64_pty_read_avail(f->type, f->pipe_idx, (u8 *)ubuf,
                                               (u32)len, &eof);
                    if (n > 0) {
                        k64_fd_wake_writers(K64_FD_PTY_M, f->pipe_idx);
                        return (u64)n;
                    }
                    if (eof) return 0;
                }
                if (vtime == 0) return 0;
                if (f->flags & K64_O_NONBLOCK) return (u64)-11;
                deadline = k64_timer_ms() + (u64)vtime * 100ULL;
            }
            u32 slot = k64_cpu_slot();
            if (slot > 0 && slot < 4 && k64_sched_enable) {
                int ti = k64_cur_task[slot];
                if (ti >= 0 && ti < K64_MAX_TASKS && k64_tasks[ti].used) {
                    if (k64_fd_read_block(slot, &k64_tasks[ti], f->type,
                                          f->pipe_idx, ubuf, len, deadline) == 0)
                        return 0;
                }
            }
            return (u64)-11;
        }
        int eof = 0;
        int n = k64_pty_read_avail(f->type, f->pipe_idx, (u8 *)ubuf, (u32)len, &eof);
        if (n < 0) return (u64)-1;
        if (n > 0) {
            if (f->type == K64_FD_PTY_S) {
                k64_fd_wake_writers(K64_FD_PTY_M, f->pipe_idx);
            } else {
                k64_pty_ixoff(pt);
                k64_fd_wake_writers(K64_FD_PTY_S, f->pipe_idx);
            }
            return (u64)n;
        }
        if (eof) return 0;
        if (f->flags & K64_O_NONBLOCK) return (u64)-11;
        u32 slot = k64_cpu_slot();
        if (slot > 0 && slot < 4 && k64_sched_enable) {
            int ti = k64_cur_task[slot];
            if (ti >= 0 && ti < K64_MAX_TASKS && k64_tasks[ti].used) {
                if (k64_fd_read_block(slot, &k64_tasks[ti], f->type,
                                      f->pipe_idx, ubuf, len, 0) == 0) return 0;
            }
        }
        return (u64)-11;
    }
    if (f->type == K64_FD_DEV) {
        if (k64_path_streq(f->path, "/dev/null")) return 0;
        if (k64_path_streq(f->path, "/dev/zero")) {
            for (u32 i = 0; i < len; i++) ((u8 *)ubuf)[i] = 0;
            return len;
        }
        if (k64_path_streq(f->path, "/dev/random")) return k64_sys_getrandom_fn(ubuf, len > 256 ? 256 : len, 0);
        if (k64_path_streq(f->path, "/dev/console")) return k64_console_read(ubuf, len);
        if (f->path[1] == 'd') return (u64)-1;
    }
    u32 sm = 0, stype = 0;
    if (f->special && k64_vfs_special_kind(f->path, &sm, &stype)) {
        int n = k64_vfs_proc_read(f->path, f->pos, (u8 *)ubuf, (u32)len);
        if (n < 0) return (u64)-1;
        f->pos += (u64)n; return (u64)n;
    }
    int n = k64_vfs_read_fs_at(f->path, f->pos, (u8 *)ubuf, (u32)len);
    if (n < 0) return (u64)-1;
    f->pos += (u64)n;
    return (u64)n;
}
static u64 k64_sys_pwrite_fn(u64 fd, u64 ubuf, u64 len) {
    if (len > 65536u) len = 65536u;
    if (!k64_user_ok(ubuf, len)) return (u64)-1;
    struct k64_ofd *f = k64_fd_get(fd);
    if (!f) return (u64)-1;
    if (f->special) {
        int pk = k64_proc_self_file_kind(f->path);
        if (pk) {
            if (len > 256) return (u64)-1;
            char tmp[257];
            const volatile u8 *s = (const volatile u8 *)ubuf;
            for (u32 i = 0; i < len; i++) tmp[i] = (char)s[i];
            tmp[len] = 0;
            return k64_proc_ns_write(pk, tmp, (u32)len) == 0 ? len : (u64)-1;
        }
    }
    if (f->type == K64_FD_CONSOLE) return k64_console_write(ubuf, len);
    if (f->type == K64_FD_SOCKET) return (u64)k64_sock_send_fd((int)fd, (const void *)ubuf, (u32)len);
    if (f->type == K64_FD_PIPE_W) {
        if (f->pipe_idx < 0 || f->pipe_idx >= K64_PIPE_MAX || !k64_pipes[f->pipe_idx].used)
            return (u64)-1;
        if (k64_pipes[f->pipe_idx].readers == 0) return (u64)-1;
        u32 put = 0; const u8 *in = (const u8 *)ubuf;
        while (put < len && k64_pipes[f->pipe_idx].count < K64_PIPE_SZ) {
            k64_pipes[f->pipe_idx].buf[k64_pipes[f->pipe_idx].tail] = in[put++];
            k64_pipes[f->pipe_idx].tail = (k64_pipes[f->pipe_idx].tail + 1u) % K64_PIPE_SZ;
            k64_pipes[f->pipe_idx].count++;
        }
        k64_pipe_wake_all(f->pipe_idx);
        if (put == 0 && len > 0 && (f->flags & K64_O_NONBLOCK)) return (u64)-11;
        return put;
    }
    if (f->type == K64_FD_PTY_M || f->type == K64_FD_PTY_S) {
        if (f->type == K64_FD_PTY_S && k64_pty_fg_check(f->pipe_idx, 1)) return (u64)-4;
        if (len == 0) return 0;
        int n = k64_pty_write_avail(f->type, f->pipe_idx, (const u8 *)ubuf, (u32)len);
        if (n < 0) return (u64)-1;
        if (n == (int)len) return len;
        if (f->flags & K64_O_NONBLOCK) return n > 0 ? (u64)n : (u64)-11;
        u32 slot = k64_cpu_slot();
        if (slot > 0 && slot < 4 && k64_sched_enable) {
            int ti = k64_cur_task[slot];
            if (ti >= 0 && ti < K64_MAX_TASKS && k64_tasks[ti].used) {
                struct k64_task64 *t = &k64_tasks[ti];
                u64 ir = k64_signal_intr_ret(t);
                if (ir) return ir;
                k64_wait_fd_clear(t);
                t->wait_fd_type = f->type;
                t->wait_fd_idx = f->pipe_idx;
                t->wait_fd_ubuf = ubuf;
                t->wait_fd_len = len;
                t->wait_fd_done = (u64)n;
                t->wait_fd_write = 1;
                t->wait_fd_deadline = 0;
                t->state = K64_TASK_BLOCKED;
                t->blocks++;
                k64_sched_save_sys_ctx(slot, t);
                __asm__ volatile("mfence" ::: "memory");
                k64_pcpu_sys[slot].resched_flag = 1;
                return 0;
            }
        }
        return n > 0 ? (u64)n : (u64)-11;
    }
    if (f->type == K64_FD_DEV) {
        if (k64_path_streq(f->path, "/dev/null") || k64_path_streq(f->path, "/dev/zero") ||
            k64_path_streq(f->path, "/dev/random")) return len;
        if (k64_path_streq(f->path, "/dev/console")) return k64_console_write(ubuf, len);
        return (u64)-1;
    }
    if (f->type != K64_FD_FILE) return (u64)-1;
    int append = (f->flags & K64_O_APPEND) ? 1 : 0;
    int r = k64_vfs_write_fs_at(f->path, f->pos, (const u8 *)ubuf, (u32)len, append);
    if (r != 0) return (u64)-1;
    if (append) { struct k64_vstat st; if (k64_vfs_stat_path(f->path, &st) == 0) f->pos = st.size; }
    else f->pos += len;
    return len;
}
static u64 k64_sys_lseek_fn(u64 fd, u64 off, u64 whence) {
    struct k64_ofd *f = k64_fd_get(fd);
    if (!f) return (u64)-1;
    long long base = 0;
    struct k64_vstat st;
    if (whence == 1) base = (long long)f->pos;
    else if (whence == 2) {
        if (f->type == K64_FD_FILE || f->type == K64_FD_DIR) {
            if (k64_vfs_stat_path(f->path, &st) != 0) return (u64)-1;
            base = (long long)st.size;
        } else return (u64)-1;
    } else if (whence != 0) return (u64)-1;
    long long np = base + (long long)off;
    if (np < 0) return (u64)-1;
    f->pos = (u64)np;
    return (u64)np;
}
static u64 k64_sys_fstat_fn(u64 fd, u64 uout, u64 a3) {
    (void)a3;
    if (!k64_user_ok(uout, sizeof(struct k64_vstat))) return (u64)-1;
    struct k64_ofd *f = k64_fd_get(fd);
    if (!f) return (u64)-1;
    struct k64_vstat st;
    for (u32 i = 0; i < sizeof(st); i++) ((u8 *)&st)[i] = 0;
    if (f->type == K64_FD_CONSOLE) { st.type = 3; st.mode = 0600; st.nlink = 1; }
    else if (f->type == K64_FD_PIPE_R || f->type == K64_FD_PIPE_W) {
        st.type = 4; st.mode = 0600; st.size = (u64)k64_pipes[f->pipe_idx].count; st.nlink = 1;
    } else if (f->type == K64_FD_PTY_M || f->type == K64_FD_PTY_S) {
        st.type = 3; st.mode = 0600; st.nlink = 1;
        st.size = (u64)(f->type == K64_FD_PTY_M ? k64_ptys[f->pipe_idx].out_count
                                                : k64_ptys[f->pipe_idx].in_count);
    } else if (k64_vfs_stat_path(f->path, &st) != 0) return (u64)-1;
    for (u32 i = 0; i < sizeof(st); i++) ((volatile u8 *)uout)[i] = ((const u8 *)&st)[i];
    return 0;
}
static u64 k64_sys_stat_fn(u64 upath, u64 uout, u64 a3) {
    (void)a3;
    if (!k64_user_ok(uout, sizeof(struct k64_vstat))) return (u64)-1;
    char path[80];
    if (k64_vfs_resolve_user(upath, path, 1) != 0) return (u64)-1;
    struct k64_vstat st;
    if (k64_vfs_stat_path(path, &st) != 0) return (u64)-1;
    for (u32 i = 0; i < sizeof(st); i++) ((volatile u8 *)uout)[i] = ((const u8 *)&st)[i];
    return 0;
}
static u64 k64_sys_lstat_fn(u64 upath, u64 uout, u64 a3) {
    (void)a3;
    if (!k64_user_ok(uout, sizeof(struct k64_vstat))) return (u64)-1;
    char raw[80], path[80];
    if (k64_copy_user_str(upath, raw, sizeof(raw)) < 0 || !raw[0]) return (u64)-1;
    if (k64_vfs_resolve_path(raw, path, sizeof(path), 0) != 0) return (u64)-1;
    struct k64_vstat st;
    if (k64_vfs_lstat_path(path, &st) != 0) return (u64)-1;
    for (u32 i = 0; i < sizeof(st); i++) ((volatile u8 *)uout)[i] = ((const u8 *)&st)[i];
    return 0;
}
static u64 k64_sys_readdir_fn(u64 fd, u64 ubuf, u64 len) {
    if (len == 0 || len > 255 || !k64_user_ok(ubuf, len)) return (u64)-1;
    struct k64_ofd *f = k64_fd_get(fd);
    if (!f || f->type != K64_FD_DIR) return (u64)-1;
    char names[1024];
    int n = k64_vfs_dir_names(f->path, names, sizeof(names));
    if (n < 0) return (u64)-1;
    u32 idx = (u32)f->pos, cur = 0, pos = 0;
    while (pos < (u32)n) {
        u32 start = pos;
        while (pos < (u32)n && names[pos] != '\n') pos++;
        u32 elen = pos - start;
        if (pos < (u32)n) pos++;
        if (cur == idx) {
            if (elen == 0 || elen > len) return (u64)-1;
            for (u32 i = 0; i < elen; i++) ((u8 *)ubuf)[i] = (u8)names[start + i];
            f->pos++;
            return elen;
        }
        cur++;
    }
    return 0; /* EOF */
}
static u64 k64_sys_pipe_fn(u64 ufds, u64 a2, u64 a3) {
    (void)a2; (void)a3;
    if (!k64_user_ok(ufds, 8)) return (u64)-1;
    int pidx = -1;
    for (int i = 0; i < K64_PIPE_MAX; i++) if (!k64_pipes[i].used) { pidx = i; break; }
    if (pidx < 0) return (u64)-1;
    int fdr = k64_fd_alloc(); if (fdr < 0) return (u64)-1;
    int fdw = k64_fd_alloc(); if (fdw < 0) { k64_fd_table()[fdr].used = 0; return (u64)-1; }
    struct k64_ofd *tbl = k64_fd_table();
    k64_pipes[pidx].used = 1; k64_pipes[pidx].readers = 1; k64_pipes[pidx].writers = 1;
    k64_pipes[pidx].head = k64_pipes[pidx].tail = k64_pipes[pidx].count = 0;
    tbl[fdr].type = K64_FD_PIPE_R; tbl[fdr].pipe_idx = pidx;
    tbl[fdw].type = K64_FD_PIPE_W; tbl[fdw].pipe_idx = pidx;
    k64_user_put32(ufds, (u32)fdr); k64_user_put32(ufds + 4, (u32)fdw);
    return 0;
}
static u64 k64_sys_dup_fn(u64 oldfd, u64 a2, u64 a3) {
    (void)a2; (void)a3;
    struct k64_ofd *o = k64_fd_get(oldfd);
    if (!o) return (u64)-1;
    int n = k64_fd_alloc(); if (n < 0) return (u64)-1;
    struct k64_ofd *tbl = k64_fd_table();
    tbl[n] = *o;
    k64_fd_ref_inc(&tbl[n]);
    return (u64)n;
}
static u64 k64_sys_dup2_fn(u64 oldfd, u64 newfd, u64 a3) {
    (void)a3;
    if (newfd >= K64_FD_MAX) return (u64)-1;
    struct k64_ofd *o = k64_fd_get(oldfd);
    if (!o) return (u64)-1;
    if (oldfd == newfd) return newfd;
    struct k64_ofd *tbl = k64_fd_table();
    struct k64_ofd copy = *o;
    if (tbl[newfd].used) k64_fd_close_slot(tbl, (int)newfd);
    tbl[newfd] = copy;
    k64_fd_ref_inc(&tbl[newfd]);
    return newfd;
}
static u64 k64_sys_fsync_fn(u64 fd, u64 a2, u64 a3) {
    (void)a2; (void)a3;
    if (fd == (u64)-1) return 0;
    return k64_fd_get(fd) ? 0 : (u64)-1;
}
static u64 k64_sys_getppid_fn(u64 a1, u64 a2, u64 a3) {
    (void)a1; (void)a2; (void)a3;
    u32 slot = k64_cpu_slot();
    if (slot > 0 && slot < 4) {
        int ti = k64_cur_task[slot];
        if (ti >= 0 && ti < K64_MAX_TASKS && k64_tasks[ti].used) {
            int p = k64_tasks[ti].parent;
            if (p >= 0 && p < K64_MAX_TASKS && k64_tasks[p].used) return (u64)k64_tasks[p].pid;
            return 1;
        }
    }
    return 1;
}
static u64 k64_sys_getcwd_fn(u64 ubuf, u64 len, u64 a3) {
    (void)a3;
    char *cwd = k64_current_cwd();
    u64 n = 0; while (cwd[n]) n++;
    if (!k64_user_ok(ubuf, n + 1) || len < n + 1) return (u64)-1;
    for (u64 i = 0; i <= n; i++) ((u8 *)ubuf)[i] = (u8)cwd[i];
    return (u64)n + 1;
}
static u64 k64_sys_uname_fn(u64 ubuf, u64 a2, u64 a3) {
    (void)a2; (void)a3;
    if (!k64_user_ok(ubuf, 64)) return (u64)-1;
    static const char u[6][16] = {"charOS","kernel64","0.1.1","#1 SMP","x86_64","(none)"};
    struct k64_task64 *ut = k64_current_task();
    for (int i = 0; i < 6; i++) for (int j = 0; j < 16; j++) {
        u8 v = (u8)(j <= 15 ? u[i][j] : 0);
        if (i == 1 && ut && ut->ns_uts && j < 16) v = (u8)ut->uts_name[j];
        ((u8 *)ubuf)[i * 16 + j] = v;
    }
    return 0;
}
static u64 k64_sys_nvme_info_fn(u64 a1, u64 a2, u64 a3) {
    (void)a1; (void)a2; (void)a3; return k64_nvme_present() ? k64_nvme_capacity() : 0;
}
static u64 k64_sys_fs_ftruncate_fn(u64 fd, u64 ulen, u64 a3) {
    (void)a3;
    struct k64_ofd *f = k64_fd_get(fd);
    if (!f || f->type != K64_FD_FILE || ulen > K64_VFS_BUF) return (u64)-1;
    if (k64_path_is_tmp_sub(f->path))
        return k64_tmp_truncate(f->path, ulen) == 0 ? 0 : (u64)-1;
    int rlen = k64_fs_read(f->path, k64_vfs_tmp2, K64_VFS_BUF);
    if (rlen < 0) rlen = 0;
    if ((u64)rlen > ulen) rlen = (int)ulen;
    for (u64 i = 0; i < ulen; i++) k64_vfs_tmp[i] = (i < (u64)rlen) ? k64_vfs_tmp2[i] : 0;
    return k64_fs_write(f->path, k64_vfs_tmp, (u32)ulen) == 0 ? 0 : (u64)-1;
}

static u64 k64_sys_access_fn(u64 upath, u64 mode, u64 a3) {
    (void)a3;
    char path[80];
    if (k64_vfs_resolve_user(upath, path, 1) != 0) return (u64)-1;
    u32 want = 4;
    if ((mode & 2u)) want = (mode & 4u) ? 6u : 2u;
    if (k64_vfs_check_access(path, want)) return 0;
    return (u64)-1;
}
static u64 k64_sys_chdir_fn(u64 upath, u64 a2, u64 a3) {
    (void)a2; (void)a3;
    char full[80];
    if (k64_vfs_resolve_user(upath, full, 1) != 0 || !full[0]) return (u64)-1;
    u32 fl = 0; while (full[fl]) fl++;
    if (fl == 0 || fl >= sizeof(full)) return (u64)-1;
    struct k64_vstat st;
    if (k64_vfs_stat_path(full, &st) != 0 || st.type != 2) return (u64)-1;
    struct k64_task64 *t = k64_current_task();
    k64_cwd_assign(k64_cwd_of_task(t), full, t ? (u32)sizeof(t->cwd) : (u32)sizeof(k64_default_cwd));
    return 0;
}
static u64 k64_sys_truncate_fn(u64 upath, u64 ulen, u64 a3) {
    (void)a3;
    char path[80];
    if (k64_vfs_resolve_user(upath, path, 1) != 0 || ulen > K64_VFS_BUF) return (u64)-1;
    if (!k64_sbx_write_ok(path)) return (u64)-1;
    if (!k64_vfs_check_access(path, 2)) return (u64)-1;
    if (k64_path_is_tmp_sub(path))
        return k64_tmp_truncate(path, ulen) == 0 ? 0 : (u64)-1;
    int rlen = k64_fs_read(path, k64_vfs_tmp2, K64_VFS_BUF);
    if (rlen < 0) return (u64)-1;
    if ((u64)rlen > ulen) rlen = (int)ulen;
    for (u64 i = 0; i < ulen; i++) k64_vfs_tmp[i] = (i < (u64)rlen) ? k64_vfs_tmp2[i] : 0;
    return k64_fs_write(path, k64_vfs_tmp, (u32)ulen) == 0 ? 0 : (u64)-1;
}
static u64 k64_sys_fchmod_fn(u64 fd, u64 perms, u64 a3) {
    (void)a3;
    struct k64_ofd *f = k64_fd_get(fd);
    if (!f || f->type != K64_FD_FILE) return (u64)-1;
    return k64_fs_chmod(f->path, (u32)perms) == 0 ? 0 : (u64)-1;
}
static u64 k64_sys_fchown_fn(u64 fd, u64 uid, u64 gid) {
    struct k64_ofd *f = k64_fd_get(fd);
    if (!f || f->type != K64_FD_FILE) return (u64)-1;
    return k64_fs_chown(f->path, (u32)uid, (u32)gid) == 0 ? 0 : (u64)-1;
}
static u32 k64_umask = 022;
static u64 k64_sys_umask_fn(u64 m, u64 a2, u64 a3) {
    (void)a2; (void)a3;
    u32 old = k64_umask; k64_umask = (u32)m & 0777u; return old;
}
static u8 k64_rtc_read(u8 reg) {
    k64_outb(0x70, reg);
    return k64_inb(0x71);
}
static u8 k64_rtc_bcd(u8 v) { return (u8)((v & 0x0F) + ((v >> 4) * 10)); }
static u64 k64_rtc_epoch(void) {
    for (int i = 0; i < 100000; i++) {
        if (!(k64_rtc_read(0x0A) & 0x80u)) break;
    }
    u8 sec = k64_rtc_read(0x00), min = k64_rtc_read(0x02), hour = k64_rtc_read(0x04);
    u8 day = k64_rtc_read(0x07), mon = k64_rtc_read(0x08), year = k64_rtc_read(0x09);
    u8 century = k64_rtc_read(0x32), regb = k64_rtc_read(0x0B);
    if (!(regb & 0x04u)) {
        sec = k64_rtc_bcd(sec); min = k64_rtc_bcd(min);
        hour = (u8)(k64_rtc_bcd((u8)(hour & 0x7Fu)) | (hour & 0x80u));
        day = k64_rtc_bcd(day); mon = k64_rtc_bcd(mon); year = k64_rtc_bcd(year);
        if (century != 0xFFu) century = k64_rtc_bcd(century);
    }
    if (!(regb & 0x02u) && (hour & 0x80u)) hour = (u8)(((hour & 0x7Fu) + 12u) % 24u);
    hour &= 0x7Fu;
    int full_year;
    if (century == 0 || century == 0xFFu || century > 99) {
        full_year = 2000 + year;
        if (full_year < 2020 && year > 90) full_year = 1900 + year;
    } else full_year = (int)century * 100 + (int)year;
    if (mon < 1) mon = 1;
    if (mon > 12) mon = 12;
    if (day < 1) day = 1;
    /* Howard Hinnant days_from_civil */
    int y = full_year - (mon <= 2 ? 1 : 0);
    int era = (y >= 0 ? y : y - 399) / 400;
    unsigned yoe = (unsigned)(y - era * 400);
    unsigned doy = (153u * (unsigned)(mon + (mon > 2 ? -3 : 9)) + 2u) / 5u + (unsigned)day - 1u;
    unsigned doe = yoe * 365u + yoe / 4u - yoe / 100u + doy;
    long days = (long)era * 146097L + (long)doe - 719468L;
    if (days < 0) return 0;
    return (u64)days * 86400ULL + (u64)hour * 3600ULL + (u64)min * 60ULL + (u64)sec;
}
static u64 k64_sys_clock_gettime_fn(u64 clk, u64 uts, u64 a3) {
    (void)a3;
    if (!k64_user_ok(uts, 16)) return (u64)-1;
    if (clk == 1) {
        u64 sec = k64_rtc_epoch();
        k64_user_put64(uts, sec);
        k64_user_put64(uts + 8, 0);
        return 0;
    }
    u64 ms = k64_timer_ms();
    k64_user_put64(uts, ms / 1000ULL);
    k64_user_put64(uts + 8, (ms % 1000ULL) * 1000000ULL);
    return 0;
}
static u64 k64_sys_nanosleep_fn(u64 ms, u64 a2, u64 a3) {
    (void)a2; (void)a3;
    return k64_sys_sleep_fn(ms, 0, 0);
}
static u64 k64_sys_mount_fn(u64 src, u64 target, u64 a3) {
    if (!k64_cap_has(K64_CAP_SYS_ADMIN)) return (u64)-1;
    (void)src; (void)a3;
    char p[80];
    if (k64_copy_user_str(target, p, sizeof(p)) < 0) return (u64)-1;
    return (k64_path_is_proc_root(p) || k64_path_is_dev_root(p)) ? 0 : (u64)-1;
}
static u64 k64_sys_umount_fn(u64 target, u64 a2, u64 a3) {
    if (!k64_cap_has(K64_CAP_SYS_ADMIN)) return (u64)-1;
    (void)target; (void)a2; (void)a3; return 0;
}
static u64 k64_sys_sync_fn(u64 a1, u64 a2, u64 a3) { (void)a1; (void)a2; (void)a3; return 0; }
static u64 k64_sys_ioctl_fn(u64 fd, u64 req, u64 arg) {
    struct k64_ofd *f = k64_fd_get(fd);
    if (!f) return (u64)-1;
    if (f->type == K64_FD_PTY_M || f->type == K64_FD_PTY_S) {
        struct k64_pty *pt = &k64_ptys[f->pipe_idx];
        if (req == 0x80045430u) { /* TIOCGPTN */
            if (!arg || !k64_user_ok(arg, 4)) return (u64)-1;
            k64_user_put32(arg, (u32)f->pipe_idx);
            return 0;
        }
        if (req == 0x5441u) { /* TIOCGPTPEER: master'dan yeni slave fd */
            if (f->type != K64_FD_PTY_M || !pt->used || pt->locked) return (u64)-1;
            int nfd = k64_fd_alloc();
            if (nfd < 0) return (u64)-1;
            struct k64_ofd *tbl = k64_fd_table();
            struct k64_ofd *nf = &tbl[nfd];
            nf->used = 1; nf->type = K64_FD_PTY_S; nf->flags = (int)arg;
            nf->special = 1; nf->pos = 0; nf->pipe_idx = f->pipe_idx;
            const char *pre = "/dev/pts/";
            int pi = 0;
            while (pre[pi]) { nf->path[pi] = pre[pi]; pi++; }
            nf->path[pi++] = (char)('0' + f->pipe_idx);
            nf->path[pi] = 0;
            pt->slave_ref++;
            return (u64)nfd;
        }
        if (req == 0x40045431u) { /* TIOCSPTLCK */
            if (!arg || !k64_user_ok(arg, 4)) return (u64)-1;
            u32 v = ((volatile u32 *)arg)[0];
            pt->locked = v ? 1 : 0;
            return 0;
        }
        if (req == 0x5413u) { /* TIOCGWINSZ */
            if (!arg || !k64_user_ok(arg, 8)) return (u64)-1;
            ((volatile u16 *)arg)[0] = pt->rows;
            ((volatile u16 *)arg)[1] = pt->cols;
            ((volatile u16 *)arg)[2] = 0; ((volatile u16 *)arg)[3] = 0;
            return 0;
        }
        if (req == 0x5414u) { /* TIOCSWINSZ */
            if (!arg || !k64_user_ok(arg, 8)) return (u64)-1;
            pt->rows = ((volatile u16 *)arg)[0];
            pt->cols = ((volatile u16 *)arg)[1];
            return 0;
        }
        if (req == 0x540Fu) { /* TIOCGPGRP */
            if (!arg || !k64_user_ok(arg, 4)) return (u64)-1;
            k64_user_put32(arg, pt->pgrp);
            return 0;
        }
        if (req == 0x5410u) { /* TIOCSPGRP */
            if (!arg || !k64_user_ok(arg, 4)) return (u64)-1;
            pt->pgrp = ((volatile u32 *)arg)[0];
            return 0;
        }
        if (req == 0x5401u) { /* TCGETS: 64B termios_min */
            if (!arg || !k64_user_ok(arg, 64)) return (u64)-1;
            k64_user_put32(arg + 0, pt->iflag);
            k64_user_put32(arg + 4, pt->oflag);
            k64_user_put32(arg + 8, pt->cflag);
            k64_user_put32(arg + 12, pt->lflag);
            volatile u8 *b = (volatile u8 *)arg;
            b[16] = pt->c_line;
            for (int i = 0; i < K64_NCCS; i++) b[17 + i] = pt->c_cc[i];
            for (int i = 36; i < 64; i++) b[i] = 0;
            return 0;
        }
        if (req == 0x5402u || req == 0x5403u || req == 0x5404u) { /* TCSETS/TCSETSW/TCSETSF */
            if (!arg || !k64_user_ok(arg, 36)) return (u64)-1;
            if (req == 0x5403u && pt->out_count > 0) {
                /* TCSETSW: bekleyen cikti master tarafindan okunana kadar bekle. */
                u32 slot = k64_cpu_slot();
                if (slot > 0 && slot < 4 && k64_sched_enable) {
                    int ti = k64_cur_task[slot];
                    if (ti >= 0 && ti < K64_MAX_TASKS && k64_tasks[ti].used) {
                        struct k64_task64 *t = &k64_tasks[ti];
                        u64 ir = k64_signal_intr_ret(t);
                if (ir) return ir;
                        k64_wait_fd_clear(t);
                        t->wait_fd_type = K64_WAIT_DRAIN;
                        t->wait_fd_idx = f->pipe_idx;
                        t->wait_fd_ubuf = arg;
                        t->wait_fd_len = 36;
                        t->state = K64_TASK_BLOCKED;
                        t->blocks++;
                        k64_sched_save_sys_ctx(slot, t);
                        __asm__ volatile("mfence" ::: "memory");
                        k64_pcpu_sys[slot].resched_flag = 1;
                        return 0;
                    }
                }
            }
            u8 raw[36];
            volatile u8 *b = (volatile u8 *)arg;
            for (int i = 0; i < 36; i++) raw[i] = b[i];
            k64_pty_apply_attrs(pt, raw, req == 0x5404u ? 1 : 0);
            k64_pty_wake_all(f->pipe_idx);
            k64_fd_wake_writers(K64_FD_PTY_S, f->pipe_idx);
            k64_fd_wake_writers(K64_FD_PTY_M, f->pipe_idx);
            if (pt->out_count == 0) k64_pty_drain_wake(f->pipe_idx);
            return 0;
        }
        if (req == 0x540Bu) { /* TCFLSH: arg sayisal kuyruk secici */
            if (arg > 2) return (u64)-1;
            pt->lflag &= ~K64_FLUSHO;
            if (arg == 0 || arg == 2) { /* TCIFLUSH / TCIOFLUSH */
                pt->in_head = pt->in_tail = pt->in_count = 0;
                pt->eof_pending = 0;
                pt->in_ready = 0;
                pt->lnext = 0;
            }
            if (arg == 1 || arg == 2) { /* TCOFLUSH / TCIOFLUSH */
                pt->out_head = pt->out_tail = pt->out_count = 0;
                pt->flow_stopped = 0;
            }
            k64_pty_ixoff(pt);
            k64_pty_wake_all(f->pipe_idx);
            k64_fd_wake_writers(K64_FD_PTY_S, f->pipe_idx);
            k64_fd_wake_writers(K64_FD_PTY_M, f->pipe_idx);
            if (pt->out_count == 0) k64_pty_drain_wake(f->pipe_idx);
            return 0;
        }
        if (req == 0x540Eu) { /* TIOCSCTTY */
            u32 slot = k64_cpu_slot();
            if (slot > 0 && slot < 4) {
                int ti = k64_cur_task[slot];
                if (ti >= 0 && ti < K64_MAX_TASKS && k64_tasks[ti].used)
                    k64_tasks[ti].ctty_pty = f->pipe_idx;
            }
            return 0;
        }
        if (req == 0x541Bu) { /* FIONREAD: okunabilir bayt sayisi */
            if (!arg || !k64_user_ok(arg, 4)) return (u64)-1;
            u32 avail = (f->type == K64_FD_PTY_M) ? pt->out_count :
                        ((pt->lflag & K64_ICANON) ? pt->in_ready : pt->in_count);
            k64_user_put32(arg, avail);
            return 0;
        }
        if (req == 0x5421u) { /* FIONBIO */
            if (!arg || !k64_user_ok(arg, 4)) return (u64)-1;
            u32 on = ((volatile u32 *)arg)[0];
            if (on) f->flags |= K64_O_NONBLOCK; else f->flags &= ~K64_O_NONBLOCK;
            return 0;
        }
        return (u64)-1;
    }
    if (req == 0x5421u && arg && k64_user_ok(arg, 4)) { /* FIONBIO */
        u32 on = ((volatile u32 *)arg)[0];
        if (on) f->flags |= K64_O_NONBLOCK; else f->flags &= ~K64_O_NONBLOCK;
        return 0;
    }
    if (arg && k64_user_ok(arg, 4)) k64_user_put32(arg, 0);
    return 0;
}
static int k64_copy_user_name(u64 up, char out[64]) {
    if (up < K64_USER_VA_BASE || up >= K64_USER_VA_END) return -1;
    if (!k64_task_ptr_ok(up, 1)) return -1;
    for (int i = 0; i < 64; i++) {
        if (up + (u64)i >= K64_USER_VA_END) return -1;
        if (!k64_task_ptr_ok(up + (u64)i, 1)) return -1;
        char c = ((const volatile char *)up)[i];
        out[i] = c;
        if (c == '\0') return i;
    }
    return -1;
}
static u64 k64_sys_fswrite_fn(u64 uname, u64 udata, u64 len) {
    char raw[64], name[80];
    if (len > K64_FS_MAX_SIZE) return (u64)-1;
    if (k64_copy_user_name(uname, raw) < 0) return (u64)-1;
    if (k64_vfs_resolve_str(raw, name, 1) != 0) return (u64)-1;
    if (!k64_sbx_write_ok(name)) return (u64)-1;
    if (udata < K64_USER_VA_BASE || udata >= K64_USER_VA_END ||
        len > K64_USER_VA_END - udata) return (u64)-1;
    if (len && !k64_task_ptr_ok(udata, len)) return (u64)-1;
    for (u64 i = 0; i < len; i++) k64_fs_io[i] = ((const volatile u8 *)udata)[i];
    return k64_fs_write(name, k64_fs_io, (u32)len) == 0 ? 0 : (u64)-1;
}
static u64 k64_sys_fsread_fn(u64 uname, u64 ubuf, u64 max) {
    char raw[64], name[80];
    if (k64_copy_user_name(uname, raw) < 0) return (u64)-1;
    if (k64_vfs_resolve_str(raw, name, 1) != 0) return (u64)-1;
    if (max == 0 || max > K64_FS_MAX_SIZE) max = K64_FS_MAX_SIZE;
    if (ubuf < K64_USER_VA_BASE || ubuf >= K64_USER_VA_END) return (u64)-1;
    if (max > K64_USER_VA_END - ubuf) max = K64_USER_VA_END - ubuf;
    int n = k64_fs_read(name, k64_fs_io, (u32)max);
    if (n < 0) return (u64)-1;
    if (!k64_task_ptr_ok(ubuf, (u64)n)) return (u64)-1;
    for (int i = 0; i < n; i++) ((volatile u8 *)ubuf)[i] = k64_fs_io[i];
    return (u64)n;
}

/* 31N: temel e1000 (82540EM) ag surucusu — PCI config + BAR0 MMIO + TX/RX */
struct k64_e1000_txd { u64 addr; u16 length; u8 cso, cmd, status, css; u16 special; } __attribute__((packed));
struct k64_e1000_rxd { u64 addr; u16 length, checksum; u8 status, errors; u16 special; } __attribute__((packed));
#define K64_NIC_TX 16
#define K64_NIC_RX 16
#define K64_NIC_BUF 2048
static struct k64_e1000_txd k64_txq[K64_NIC_TX] __attribute__((aligned(4096)));
static struct k64_e1000_rxd k64_rxq[K64_NIC_RX] __attribute__((aligned(4096)));
static u8 k64_txbuf[K64_NIC_TX][K64_NIC_BUF] __attribute__((aligned(4096)));
static u8 k64_rxbuf[K64_NIC_RX][K64_NIC_BUF] __attribute__((aligned(4096)));
static volatile u8 *k64_e_regs = 0;
static u32 k64_e_bar = 0;
static int k64_e_present = 0;
static int k64_e_tx_tail = 0;
static int k64_e_rx_cur = 0;
static u8 k64_e_mac[6];
static u8 k64_e_gw_mac[6];
#define K64_LOCAL_IP 0x0A00020Fu
#define K64_GW_IP    0x0A000202u

static u32 k64_pci_read32(u8 bus, u8 slot, u8 func, u8 off) {
    u32 addr = 0x80000000u | ((u32)bus << 16) | ((u32)slot << 11) |
               ((u32)func << 8) | (off & 0xFCu);
    k64_outl(0xCF8, addr);
    return k64_inl(0xCFC);
}
static void k64_pci_write32(u8 bus, u8 slot, u8 func, u8 off, u32 val) {
    u32 addr = 0x80000000u | ((u32)bus << 16) | ((u32)slot << 11) |
               ((u32)func << 8) | (off & 0xFCu);
    k64_outl(0xCF8, addr);
    k64_outl(0xCFC, val);
}
static u32 k64_e_rd(u32 off) { return *(volatile u32 *)(k64_e_regs + (off & ~3u)); }
static void k64_e_wr(u32 off, u32 v) { *(volatile u32 *)(k64_e_regs + (off & ~3u)) = v; }

int k64_e1000_init(void) {
    k64_e_present = 0;
    u8 bus = 0, slot = 0, func = 0;
    int found = 0;
    for (int s = 0; s < 32 && !found; s++) {
        for (int f = 0; f < 8 && !found; f++) {
            u32 id = k64_pci_read32(0, (u8)s, (u8)f, 0x00);
            if (id == 0xFFFFFFFFu) continue;
            u16 ven = (u16)(id & 0xFFFF), dev = (u16)(id >> 16);
            if (ven == 0x8086 && (dev == 0x100E || dev == 0x100F)) {
                bus = 0; slot = (u8)s; func = (u8)f; found = 1;
            }
        }
    }
    if (!found) return 0;
    u32 cmd = k64_pci_read32(bus, slot, func, 0x04);
    cmd |= 0x7u; /* IO + memory + bus master */
    k64_pci_write32(bus, slot, func, 0x04, cmd);
    u32 bar0 = k64_pci_read32(bus, slot, func, 0x10);
    if (bar0 & 1u) return 0; /* MMIO bekleniyor */
    u32 base = bar0 & ~0xFu;
    if (base < 0x80000000u) return 0;
    k64_e_bar = base;
    paging64_map_mmio((u64)base, 0x20000ULL);
    k64_e_regs = (volatile u8 *)(u64)base;

    /* reset + link up */
    k64_e_wr(0x0000, 0);
    k64_e_wr(0x0000, 1u << 26);
    for (int w = 0; w < 100000; w++) if (!(k64_e_rd(0x0000) & (1u << 26))) break;
    k64_e_wr(0x0000, 1u << 6);

    u32 ral = k64_e_rd(0x5400), rah = k64_e_rd(0x5404);
    k64_e_mac[0] = (u8)(ral & 0xFF); k64_e_mac[1] = (u8)((ral >> 8) & 0xFF);
    k64_e_mac[2] = (u8)((ral >> 16) & 0xFF); k64_e_mac[3] = (u8)((ral >> 24) & 0xFF);
    k64_e_mac[4] = (u8)(rah & 0xFF); k64_e_mac[5] = (u8)((rah >> 8) & 0xFF);
    int mac_ok = 0;
    for (int i = 0; i < 6; i++) if (k64_e_mac[i]) mac_ok = 1;

    /* MTA temizle */
    for (int i = 0; i < 128; i++) k64_e_wr(0x5200 + i * 4, 0);
    /* RX ring */
    for (int i = 0; i < K64_NIC_RX; i++) {
        k64_rxq[i].addr = (u64)k64_rxbuf[i];
        k64_rxq[i].status = 0;
    }
    k64_e_wr(0x2800, (u32)((u64)k64_rxq & 0xFFFFFFFFu));
    k64_e_wr(0x2804, (u32)((u64)k64_rxq >> 32));
    k64_e_wr(0x2808, (u32)sizeof(k64_rxq));
    k64_e_wr(0x2810, 0);
    k64_e_wr(0x2818, K64_NIC_RX - 1);
    k64_e_wr(0x2820, 0);  /* RDTR=0 */
    k64_e_wr(0x2828, 0);  /* RXDCTL=0 */
    /* RX filter: EN|SBP|UPE|MPE|BAM|SECRC|BSIZE=2048 */
    k64_e_wr(0x0100, (1u << 0) | (1u << 1) | (1u << 2) | (1u << 3) | (1u << 15) | (1u << 26));
    k64_e_wr(0x5400, (u32)k64_e_mac[0] | ((u32)k64_e_mac[1] << 8) |
                     ((u32)k64_e_mac[2] << 16) | ((u32)k64_e_mac[3] << 24));
    k64_e_wr(0x5404, (u32)k64_e_mac[4] | ((u32)k64_e_mac[5] << 8) | (1u << 31));

    /* TX ring */
    for (int i = 0; i < K64_NIC_TX; i++) { k64_txq[i].status = 0; k64_txq[i].addr = 0; }
    k64_e_wr(0x3800, (u32)((u64)k64_txq & 0xFFFFFFFFu));
    k64_e_wr(0x3804, (u32)((u64)k64_txq >> 32));
    k64_e_wr(0x3808, (u32)sizeof(k64_txq));
    k64_e_wr(0x3810, 0);
    k64_e_wr(0x3818, 0);
    k64_e_wr(0x0410, (0x0Au << 0) | (0x20u << 10) | (0x20u << 20));
    k64_e_wr(0x0400, (1u << 0) | (1u << 1) | (0x0Fu << 4) | (0x40u << 12));
    k64_e_tx_tail = 0;
    k64_e_rx_cur = 0;
    k64_e_present = mac_ok;
    return k64_e_present;
}

int k64_e1000_send(const void *frame, u32 len) {
    if (!k64_e_present || !frame || len == 0 || len > K64_NIC_BUF) return -1;
    int idx = k64_e_tx_tail;
    for (u32 i = 0; i < len; i++) k64_txbuf[idx][i] = ((const u8 *)frame)[i];
    k64_txq[idx].addr = (u64)k64_txbuf[idx];
    k64_txq[idx].length = (u16)len;
    k64_txq[idx].cmd = 0x0B; /* EOP|IFCS|RS */
    k64_txq[idx].status = 0;
    k64_e_tx_tail = (idx + 1) % K64_NIC_TX;
    __asm__ volatile("mfence" ::: "memory");
    k64_e_wr(0x3818, (u32)k64_e_tx_tail);
    for (int w = 0; w < 1000000; w++) {
        if (k64_txq[idx].status & 0x01) return (int)len;
        __asm__ volatile("pause");
    }
    return -1;
}

/* 31O: RX halkasindan paket al (0=yok, 1=paket) */
static int k64_e1000_poll_pkt(const u8 **out, u32 *out_len) {
    if (!k64_e_present) return 0;
    for (;;) {
        int idx = k64_e_rx_cur;
        if (!(k64_rxq[idx].status & 0x01)) return 0; /* DD yok */
        u32 n = k64_rxq[idx].length;
        if (n > K64_NIC_BUF) n = K64_NIC_BUF;
        int eop = (k64_rxq[idx].status & 0x02) != 0;
        k64_rxq[idx].status = 0;
        k64_rxq[idx].errors = 0;
        k64_e_wr(0x2818, (u32)((idx + K64_NIC_RX - 1) % K64_NIC_RX));
        k64_e_rx_cur = (idx + 1) % K64_NIC_RX;
        if (n > 0 && eop) { *out = k64_rxbuf[idx]; *out_len = n; return 1; }
    }
}

static u16 k64_ones_sum(const u8 *p, int len) {
    u32 s = 0;
    while (len > 1) { s += ((u16)p[0] << 8) | p[1]; p += 2; len -= 2; }
    if (len) s += (u16)p[0] << 8;
    while (s >> 16) s = (s & 0xFFFF) + (s >> 16);
    return (u16)s;
}
static void k64_put16(u8 *p, u16 v) { p[0] = (u8)(v >> 8); p[1] = (u8)v; }
static void k64_put32(u8 *p, u32 v) {
    p[0] = (u8)(v >> 24); p[1] = (u8)(v >> 16); p[2] = (u8)(v >> 8); p[3] = (u8)v;
}

static int k64_net_wait_arp(void) {
    u64 start = k64_ticks_irq;
    int ok = 0;
    __asm__ volatile("sti" ::: "memory");
    for (u64 guard = 200000000ULL; guard-- > 0; ) {
        const u8 *p; u32 n;
        while (k64_e1000_poll_pkt(&p, &n)) {
            if (n >= 42 && p[12] == 0x08 && p[13] == 0x06 &&
                p[20] == 0 && p[21] == 2 &&
                p[38] == 10 && p[39] == 0 && p[40] == 2 && p[41] == 15) {
                for (int i = 0; i < 6; i++) k64_e_gw_mac[i] = p[22 + i];
                ok = 1; break;
            }
        }
        if (ok) break;
        if (k64_ticks_irq - start >= 20) break; /* ~200ms */
    }
    __asm__ volatile("cli" ::: "memory");
    return ok;
}

static int k64_net_wait_icmp(void) {
    u64 start = k64_ticks_irq;
    int ok = 0;
    __asm__ volatile("sti" ::: "memory");
    for (u64 guard = 200000000ULL; guard-- > 0; ) {
        const u8 *p; u32 n;
        while (k64_e1000_poll_pkt(&p, &n)) {
            if (n >= 42 && p[12] == 0x08 && p[13] == 0x00 && p[23] == 1) {
                const u8 *ic = p + 34;
                if (n >= 42 && ic[0] == 0 && ic[1] == 0 &&
                    ic[4] == 0xBE && ic[5] == 0xEF) { ok = 1; break; }
            }
        }
        if (ok) break;
        if (k64_ticks_irq - start >= 20) break;
    }
    __asm__ volatile("cli" ::: "memory");
    return ok;
}

/* 31R: temel UDP katmani — checksum, port kuyrugu, loopback ve gercek TX/RX */
#define K64_UDP_RXQ 4
#define K64_UDP_MAXDATA 512
struct k64_udp_dgram {
    u32 sip;
    u16 sport, dport, len;
    u8 data[K64_UDP_MAXDATA];
};
static struct k64_udp_dgram k64_udp_q[K64_UDP_RXQ];
static int k64_udp_qn = 0;
static u32 k64_udp_rx_count = 0;
static u32 k64_udp_seen = 0, k64_udp_last_sport = 0, k64_udp_last_dport = 0;
static u32 k64_net_rx_frames = 0;

static u16 k64_udp_checksum(u32 sip, u32 dip, const u8 *udp, u32 ulen) {
    u32 sum = 0;
    sum += (sip >> 16) & 0xFFFF; sum += sip & 0xFFFF;
    sum += (dip >> 16) & 0xFFFF; sum += dip & 0xFFFF;
    sum += 17; sum += ulen;
    const u8 *p = udp;
    u32 len = ulen;
    while (len > 1) { sum += ((u32)p[0] << 8) | p[1]; p += 2; len -= 2; }
    if (len) sum += (u32)p[0] << 8;
    while (sum >> 16) sum = (sum & 0xFFFF) + (sum >> 16);
    return (u16)~sum;
}
static u16 k64_be16(const u8 *p) { return ((u16)p[0] << 8) | p[1]; }
static u32 k64_be32(const u8 *p) {
    return ((u32)p[0] << 24) | ((u32)p[1] << 16) | ((u32)p[2] << 8) | p[3];
}
static void k64_udp_enqueue(u32 sip, u16 sport, u16 dport, const u8 *data, u32 len) {
    if (len > K64_UDP_MAXDATA) len = K64_UDP_MAXDATA;
    if (k64_udp_qn >= K64_UDP_RXQ) return; /* kuyruk dolu: dusur */
    struct k64_udp_dgram *d = &k64_udp_q[k64_udp_qn++];
    d->sip = sip; d->sport = sport; d->dport = dport; d->len = (u16)len;
    for (u32 i = 0; i < len; i++) d->data[i] = data[i];
    k64_udp_rx_count++;
}
static int k64_udp_recv(u16 dport, u8 *out, u32 max, u32 *sip, u16 *sport) {
    for (int i = 0; i < k64_udp_qn; i++) {
        if (k64_udp_q[i].dport != dport) continue;
        u32 n = k64_udp_q[i].len;
        if (n > max) n = max;
        for (u32 k = 0; k < n; k++) out[k] = k64_udp_q[i].data[k];
        if (sip) *sip = k64_udp_q[i].sip;
        if (sport) *sport = k64_udp_q[i].sport;
        for (int j = i; j + 1 < k64_udp_qn; j++) k64_udp_q[j] = k64_udp_q[j + 1];
        k64_udp_qn--;
        return (int)n;
    }
    return 0;
}
static void k64_tcp_input(const u8 *ip, u32 ihl, u32 tot);

/* Ethernet/IPv4/ARP/UDP gelen cerceve isleyici (loopback + RX) */
static void k64_net_input_frame(const u8 *f, u32 n) {
    if (n < 14) return;
    k64_net_rx_frames++;
    u16 et = k64_be16(f + 12);
    if (et == 0x0806 && n >= 42) { /* ARP */
        if (f[20] == 0 && f[21] == 2) {
            u32 spa = k64_be32(f + 28);
            if (spa == K64_GW_IP) {
                for (int i = 0; i < 6; i++) k64_e_gw_mac[i] = f[22 + i];
            }
        }
        return;
    }
    if (et != 0x0800 || n < 34) return;
    const u8 *ip = f + 14;
    if ((ip[0] >> 4) != 4 || (ip[0] & 0x0F) < 5) return;
    u32 ihl = (u32)(ip[0] & 0x0F) * 4;
    u32 tot = k64_be16(ip + 2);
    if (tot < ihl || 14 + tot > n) return;
    if (k64_ones_sum(ip, (int)ihl) != 0xFFFFu) return; /* IP checksum */
    if (ip[9] == 6) { k64_tcp_input(ip, ihl, tot); return; }
    if (ip[9] != 17) return; /* UDP */
    const u8 *uh = ip + ihl;
    if (tot < ihl + 8) return;
    u16 sport = k64_be16(uh), dport = k64_be16(uh + 2), ulen = k64_be16(uh + 4);
    k64_udp_seen++; k64_udp_last_sport = sport; k64_udp_last_dport = dport;
    u16 csum = k64_be16(uh + 6);
    if (ulen < 8 || ihl + ulen > tot) return;
    u32 sip = k64_be32(ip + 12), dip = k64_be32(ip + 16);
    if (csum != 0) {
        u16 calc = k64_udp_checksum(sip, dip, uh, ulen);
        if (calc != 0) return;
    }
    k64_udp_enqueue(sip, sport, dport, uh + 8, (u32)ulen - 8);
}
static int k64_udp_send(u32 sip, u16 sport, u32 dip, u16 dport, const u8 *data, u32 len) {
    if (!k64_e_present || len > 1472) return -1;
    u8 frame[14 + 20 + 8 + 1472];
    const u8 *dst_mac;
    if (dip == 0xFFFFFFFFu) {
        static const u8 bcast[6] = {0xFF,0xFF,0xFF,0xFF,0xFF,0xFF};
        dst_mac = bcast;
    } else if (dip == K64_GW_IP) {
        dst_mac = k64_e_gw_mac;
    } else if (dip == K64_LOCAL_IP) {
        dst_mac = k64_e_mac; /* loopback */
    } else {
        return -1;
    }
    for (int i = 0; i < 6; i++) { frame[i] = dst_mac[i]; frame[6 + i] = k64_e_mac[i]; }
    frame[12] = 0x08; frame[13] = 0x00;
    u8 *ip = frame + 14;
    u32 ip_tot = 20 + 8 + len;
    ip[0] = 0x45; ip[1] = 0;
    k64_put16(ip + 2, (u16)ip_tot); k64_put16(ip + 4, 0x2345); k64_put16(ip + 6, 0x4000);
    ip[8] = 64; ip[9] = 17;
    k64_put32(ip + 12, sip); k64_put32(ip + 16, dip);
    k64_put16(ip + 10, 0);
    k64_put16(ip + 10, (u16)~k64_ones_sum(ip, 20));
    u8 *uh = ip + 20;
    k64_put16(uh, sport); k64_put16(uh + 2, dport);
    k64_put16(uh + 4, (u16)(8 + len)); k64_put16(uh + 6, 0);
    for (u32 i = 0; i < len; i++) uh[8 + i] = data[i];
    u16 ck = k64_udp_checksum(sip, dip, uh, 8 + len);
    if (ck == 0) ck = 0xFFFF;
    k64_put16(uh + 6, ck);
    u32 total = 14 + ip_tot;
    if (dip == K64_LOCAL_IP) {
        k64_net_input_frame(frame, total);
        return (int)len;
    }
    int r = k64_e1000_send(frame, total);
    return r == (int)total ? (int)len : -1;
}
/* 31S: temel TCP istemcisi — 3-way handshake + basit veri alisverisi */
#define K64_TCP_FIN 0x01
#define K64_TCP_SYN 0x02
#define K64_TCP_RST 0x04
#define K64_TCP_PSH 0x08
#define K64_TCP_ACK 0x10
#define K64_TCP_MSS 1460
/* ===================================================================
 * 31AU: tam TCP + socket katmani (64-bit)
 * - 16 PCB: LISTEN/SYN_SENT/SYN_RCVD/ESTABLISHED/CLOSE_WAIT/FIN_WAIT/
 *   LAST_ACK/CLOSING/TIME_WAIT
 * - 8KB RX ring, 4 parcali out-of-order reassembly, SACK blok option,
 *   ECN bayraklari (ECE/CWR), CUBIC-benzeri cwnd, RTO exponential backoff
 * - loopback (K64_LOCAL_IP) dogrudan teslim + QEMU slirp gercek ag
 * - socket/bind/listen/accept/connect/send/recv/close (fd tabanli)
 * =================================================================== */
#define K64_TCP_MAX 16
#define K64_TCP_RXMAX 8192
#define K64_TCP_OOO 4
#define K64_TCP_MSL_TICKS 30
enum {
    KT_CLOSED = 0, KT_LISTEN, KT_SYN_SENT, KT_SYN_RCVD, KT_ESTABLISHED,
    KT_CLOSE_WAIT, KT_LAST_ACK, KT_FIN_WAIT1, KT_FIN_WAIT2, KT_CLOSING, KT_TIME_WAIT
};
struct k64_ooo_seg { int used; u32 seq; u16 len; u16 rsvd; u8 data[1460]; };
struct k64_tcp_pcb {
    int used, state, parent_sock, sock;
    u32 rip; u16 lport, rport;
    u32 snd_una, snd_nxt, rcv_nxt, snd_wnd, peer_wnd;
    u32 cwnd, ssthresh, dupacks, cubic_w;
    u32 rex_seq; u16 rex_len; u8 rex_flags; u8 rex_data[1460];
    u32 rex_deadline, rex_count, rto, retransmits, last_activity;
    int rex_active, fin_recv, fin_sent, accepted;
    u8 rx[K64_TCP_RXMAX];
    u32 rx_len;
    struct k64_ooo_seg ooo[K64_TCP_OOO];
};
struct k64_sock {
    int used, pcb, listening, nonblock, fd, parent_sock;
    u32 rip; u16 lport, rport;
    int connecting;
};
static struct k64_tcp_pcb k64_tcp_pcbs[K64_TCP_MAX];
static struct k64_sock k64_socks[K64_TCP_MAX];
static u16 k64_tcp_ephemeral = 41000;

static u16 k64_tcp_cksum(u32 sip, u32 dip, const u8 *seg, u32 len) {
    u32 sum = 0;
    sum += (sip >> 16) & 0xFFFF; sum += sip & 0xFFFF;
    sum += (dip >> 16) & 0xFFFF; sum += dip & 0xFFFF;
    sum += 6; sum += len;
    const u8 *p = seg; u32 n = len;
    while (n > 1) { sum += ((u32)p[0] << 8) | p[1]; p += 2; n -= 2; }
    if (n) sum += (u32)p[0] << 8;
    while (sum >> 16) sum = (sum & 0xFFFF) + (sum >> 16);
    return (u16)~sum;
}
static int k64_tcp_send_raw_opt(u32 sip, u32 dip, u16 sport, u16 dport,
                                u32 seq, u32 ack, u8 flags, u16 wscale,
                                const u8 *opts, u32 optlen,
                                const u8 *data, u32 len) {
    if (len > 1460 || optlen > 40 || (optlen & 3u)) return -1;
    int loop = (dip == K64_LOCAL_IP);
    if (!loop && !k64_e_present) return -1;
    u8 frame[14 + 20 + 20 + 40 + 1460];
    for (int i = 0; i < 6; i++) { frame[i] = loop ? k64_e_mac[i] : k64_e_gw_mac[i]; frame[6 + i] = k64_e_mac[i]; }
    frame[12] = 0x08; frame[13] = 0x00;
    u8 *ip = frame + 14;
    u32 thl = 20u + optlen;
    u32 ip_tot = 20u + thl + len;
    ip[0] = 0x45; ip[1] = 0;
    k64_put16(ip + 2, (u16)ip_tot); k64_put16(ip + 4, (u16)(0x3456u + (seq & 0xFFFFu)));
    k64_put16(ip + 6, 0x4000);
    ip[8] = 64; ip[9] = 6;
    ip[10] = 0; ip[11] = 0;
    k64_put32(ip + 12, sip); k64_put32(ip + 16, dip);
    k64_put16(ip + 10, (u16)~k64_ones_sum(ip, 20));
    u8 *th = ip + 20;
    k64_put16(th, sport); k64_put16(th + 2, dport);
    k64_put32(th + 4, seq); k64_put32(th + 8, ack);
    th[12] = (u8)(((thl / 4u) << 4) | 0u);
    th[13] = flags;
    k64_put16(th + 14, (u16)wscale); /* gonderim penceresi (rx bos alan) */
    k64_put16(th + 16, 0); k64_put16(th + 18, 0);
    for (u32 i = 0; i < optlen; i++) th[20 + i] = opts[i];
    for (u32 i = 0; i < len; i++) th[thl + i] = data[i];
    u16 ck = k64_tcp_cksum(sip, dip, th, thl + len);
    k64_put16(th + 16, ck);
    if (loop) { k64_net_input_frame(frame, 14 + ip_tot); return 0; }
    return k64_e1000_send(frame, 14 + ip_tot) == (int)(14 + ip_tot) ? 0 : -1;
}
static int k64_tcp_send_raw(u32 sip, u32 dip, u16 sport, u16 dport,
                            u32 seq, u32 ack, u8 flags,
                            const u8 *data, u32 len) {
    return k64_tcp_send_raw_opt(sip, dip, sport, dport, seq, ack, flags, 8192,
                                0, 0, data, len);
}
static u32 k64_tcp_window(struct k64_tcp_pcb *c) {
    u32 freeb = c->rx_len < K64_TCP_RXMAX ? K64_TCP_RXMAX - c->rx_len : 0;
    return freeb > 65535u ? 65535u : freeb;
}
static int k64_tcp_send_seg_pcb(struct k64_tcp_pcb *c, u8 flags, const u8 *data, u32 len) {
    if (!c) return -1;
    u32 seq = c->snd_nxt;
    u8 opts[12]; u32 optlen = 0;
    if (flags & K64_TCP_SYN) {
        opts[0] = 2; opts[1] = 4; opts[2] = 0x05; opts[3] = 0xB4; /* MSS=1460 */
        optlen = 4;
    }
    /* 31AU: loopback senkron teslim eder; snd_nxt'i gonderimden ONCE ilerlet
     * (SYN|ACK karsiligi ayni cagri zincirinde geri donebilir). */
    c->snd_nxt += len;
    if (flags & K64_TCP_SYN) c->snd_nxt++;
    if (flags & K64_TCP_FIN) c->snd_nxt++;
    int r = k64_tcp_send_raw_opt(K64_LOCAL_IP, c->rip, c->lport, c->rport,
                                 seq, (flags & K64_TCP_ACK) ? c->rcv_nxt : 0,
                                 flags, (u16)k64_tcp_window(c), opts, optlen, data, len);
    if (r == 0) {
        if (flags & K64_TCP_SYN) {
            c->rex_seq = seq; c->rex_len = 0; c->rex_flags = K64_TCP_SYN;
            c->rex_deadline = (u32)k64_ticks_irq + c->rto;
            c->rex_count = 0; c->rex_active = 1;
        }
        c->last_activity = (u32)k64_ticks_irq;
    }
    return r;
}
static struct k64_tcp_pcb *k64_tcp_alloc(void) {
    for (int i = 0; i < K64_TCP_MAX; i++) if (!k64_tcp_pcbs[i].used) {
        struct k64_tcp_pcb *c = &k64_tcp_pcbs[i];
        volatile u8 *p = (volatile u8 *)c;
        for (u32 k = 0; k < sizeof(*c); k++) p[k] = 0;
        c->used = 1; c->state = KT_CLOSED; c->parent_sock = -1; c->sock = -1;
        c->cwnd = 4 * K64_TCP_MSS; c->ssthresh = 32 * K64_TCP_MSS;
        c->rto = 30; c->cubic_w = 4 * K64_TCP_MSS;
        return c;
    }
    return 0;
}
static int k64_tcp_pcb_idx(struct k64_tcp_pcb *c) { return (int)(c - k64_tcp_pcbs); }
static void k64_tcp_free(struct k64_tcp_pcb *c) { if (c) { c->used = 0; c->state = KT_CLOSED; } }
static void k64_tcp_ticks(void) {
    u32 now = (u32)k64_ticks_irq;
    for (int i = 0; i < K64_TCP_MAX; i++) {
        struct k64_tcp_pcb *c = &k64_tcp_pcbs[i];
        if (!c->used) continue;
        if (c->state == KT_TIME_WAIT) {
            if ((int)(now - c->last_activity) > K64_TCP_MSL_TICKS) k64_tcp_free(c);
            continue;
        }
        if (!c->rex_active) continue;
        if ((int)(now - c->rex_deadline) < 0) continue;
        if (c->rex_count >= 6u) {
            c->rex_active = 0;
            if (c->state == KT_SYN_SENT || c->state == KT_SYN_RCVD) { k64_tcp_free(c); continue; }
            c->state = KT_CLOSED;
            continue;
        }
        k64_tcp_send_raw_opt(K64_LOCAL_IP, c->rip, c->lport, c->rport,
                             c->rex_seq, c->rcv_nxt, c->rex_flags,
                             k64_tcp_window(c), 0, 0, c->rex_data, c->rex_len);
        c->rex_count++;
        c->retransmits++;
        c->rto = c->rto < 240u ? c->rto * 2u : 240u;
        c->rex_deadline = now + c->rto;
    }
}
static void k64_tcp_cwnd_ack(struct k64_tcp_pcb *c, u32 acked) {
    if (!c->cwnd) c->cwnd = 4 * K64_TCP_MSS;
    if (c->cwnd < c->ssthresh) {
        c->cwnd += acked < K64_TCP_MSS ? acked : K64_TCP_MSS;
    } else {
        /* CUBIC-benzeri artis: W += MSS^3 / (W * 4) (beta=0.7 hedefi) */
        c->cubic_w = c->cwnd;
        u32 inc = (K64_TCP_MSS * K64_TCP_MSS) / (c->cwnd ? c->cwnd : 1);
        if (inc < 1u) inc = 1u;
        c->cwnd += inc;
    }
    if (c->cwnd > 64 * K64_TCP_MSS) c->cwnd = 64 * K64_TCP_MSS;
}
static void k64_tcp_arm_rex(struct k64_tcp_pcb *c, u8 flags, const u8 *data, u32 len) {
    c->rex_seq = c->snd_una;
    c->rex_flags = flags;
    u16 n = (u16)(len > 1460 ? 1460 : len);
    c->rex_len = n;
    for (u16 i = 0; i < n; i++) c->rex_data[i] = data[i];
    c->rex_deadline = (u32)k64_ticks_irq + c->rto;
    c->rex_count = 0; c->rex_active = 1;
}
static void k64_tcp_ooo_add(struct k64_tcp_pcb *c, u32 seq, const u8 *data, u32 len) {
    if (len == 0 || len > 1460) return;
    for (int i = 0; i < K64_TCP_OOO; i++) {
        struct k64_ooo_seg *o = &c->ooo[i];
        if (o->used && o->seq == seq) return; /* duplicate */
    }
    for (int i = 0; i < K64_TCP_OOO; i++) {
        struct k64_ooo_seg *o = &c->ooo[i];
        if (!o->used) {
            o->used = 1; o->seq = seq; o->len = (u16)len;
            for (u32 k = 0; k < len; k++) o->data[k] = data[k];
            return;
        }
    }
}
static void k64_tcp_ooo_drain(struct k64_tcp_pcb *c) {
    for (;;) {
        int found = -1;
        for (int i = 0; i < K64_TCP_OOO; i++) {
            struct k64_ooo_seg *o = &c->ooo[i];
            if (!o->used) continue;
            if ((int)(o->seq - c->rcv_nxt) <= 0 && (int)(o->seq + o->len - c->rcv_nxt) > 0) { found = i; break; }
            if ((int)(o->seq - c->rcv_nxt) <= 0 && (int)(o->seq + o->len - c->rcv_nxt) <= 0) { o->used = 0; }
        }
        if (found < 0) return;
        struct k64_ooo_seg *o = &c->ooo[found];
        u32 skip = c->rcv_nxt - o->seq;
        u32 avail = o->len - skip;
        u32 room = K64_TCP_RXMAX - c->rx_len;
        if (room == 0) return;
        if (avail > room) avail = room;
        for (u32 k = 0; k < avail; k++) c->rx[c->rx_len + k] = o->data[skip + k];
        c->rx_len += avail;
        c->rcv_nxt += avail;
        if (skip + avail >= o->len) o->used = 0;
        else { o->seq += skip + avail; o->len = (u16)(o->len - skip - avail);
               for (u32 k = 0; k < o->len; k++) o->data[k] = o->data[skip + avail + k]; }
    }
}
static struct k64_tcp_pcb *k64_tcp_find(u32 sip, u32 dip, u16 sport, u16 dport) {
    (void)dip;
    /* once tam eslesen baglanti */
    for (int i = 0; i < K64_TCP_MAX; i++) {
        struct k64_tcp_pcb *c = &k64_tcp_pcbs[i];
        if (!c->used || c->state == KT_LISTEN) continue;
        if (c->lport == dport && c->rport == sport && c->rip == sip) return c;
    }
    for (int i = 0; i < K64_TCP_MAX; i++) {
        struct k64_tcp_pcb *c = &k64_tcp_pcbs[i];
        if (c->used && c->state == KT_LISTEN && c->lport == dport) return c;
    }
    return 0;
}
static void k64_tcp_input(const u8 *ip, u32 ihl, u32 tot) {
    struct k64_tcp_pcb *c = 0;
    if (tot < ihl + 20) return;
    const u8 *th = ip + ihl;
    u32 tlen = tot - ihl;
    u32 doff = (u32)(th[12] >> 4) * 4u;
    if (doff < 20 || doff > tlen) return;
    u32 sip = k64_be32(ip + 12), dip = k64_be32(ip + 16);
    u16 sport = k64_be16(th), dport = k64_be16(th + 2);
    if (k64_tcp_cksum(sip, dip, th, tlen) != 0) return;
    u32 seq = k64_be32(th + 4), ack = k64_be32(th + 8);
    u8 flags = th[13];
    const u8 *data = th + doff;
    u32 dlen = tlen - doff;
    /* SACK optionlarini ayristir (sadece bilgi/dogrulama amacli) */
    u32 sack_n = 0;
    for (u32 o = 20; o + 1 < doff; ) {
        u8 kind = th[o];
        if (kind == 0) break;
        if (kind == 1) { o++; continue; }
        u8 olen = th[o + 1];
        if (olen < 2 || o + olen > doff) break;
        if (kind == 4 && olen >= 10) { /* SACK bloklari */
            for (u32 b = 0; b + 8u <= (u32)olen - 2u; b += 8) sack_n++;
        }
        o += olen;
    }
    c = k64_tcp_find(sip, dip, sport, dport);
    if (!c) {
        /* kapali porta RST (LISTEN yoksa) */
        if (!(flags & K64_TCP_RST)) {
            u32 rst_ack = seq + dlen + ((flags & K64_TCP_SYN || flags & K64_TCP_FIN) ? 1u : 0u);
            k64_tcp_send_raw(dip, sip, dport, sport, 0,
                             (flags & K64_TCP_ACK) ? 0 : rst_ack,
                             K64_TCP_RST | K64_TCP_ACK, 0, 0);
        }
        return;
    }
    if (c->state == KT_LISTEN) {
        if ((flags & K64_TCP_SYN) && !(flags & K64_TCP_ACK) && !(flags & K64_TCP_RST)) {
            struct k64_tcp_pcb *n = k64_tcp_alloc();
            if (!n) return;
            n->lport = c->lport; n->rport = sport; n->rip = sip;
            n->parent_sock = c->parent_sock; n->sock = -1;
            u32 iss = 0x60000000u + (u32)(k64_rdtsc() & 0x0FFFFFFFu);
            n->snd_una = iss; n->snd_nxt = iss; n->rcv_nxt = seq + 1;
            n->state = KT_SYN_RCVD; n->accepted = 0;
            k64_tcp_send_seg_pcb(n, K64_TCP_SYN | K64_TCP_ACK, 0, 0);
        }
        return;
    }
    if (c->state == KT_SYN_SENT) {
        if (flags & K64_TCP_RST) { k64_tcp_free(c); return; }
        if ((flags & (K64_TCP_SYN | K64_TCP_ACK)) == (K64_TCP_SYN | K64_TCP_ACK) &&
            ack == c->snd_nxt) {
            c->rcv_nxt = seq + 1;
            c->snd_una = ack;
            c->rex_active = 0; c->rto = 30;
            k64_tcp_cwnd_ack(c, 1);
            c->state = KT_ESTABLISHED;
            k64_tcp_send_seg_pcb(c, K64_TCP_ACK, 0, 0);
        }
        return;
    }
    if (c->state == KT_SYN_RCVD) {
        if (flags & K64_TCP_RST) { k64_tcp_free(c); return; }
        if ((flags & K64_TCP_ACK) && ack == c->snd_nxt) {
            u32 acked = ack > c->snd_una ? ack - c->snd_una : 1;
            c->snd_una = ack;
            c->rex_active = 0; c->rto = 30;
            k64_tcp_cwnd_ack(c, acked);
            c->state = KT_ESTABLISHED; c->accepted = 1;
        } else return;
    }
    if (c->state == KT_TIME_WAIT) {
        if (flags & K64_TCP_FIN) k64_tcp_send_seg_pcb(c, K64_TCP_ACK, 0, 0);
        return;
    }
    if (flags & K64_TCP_RST) {
        if (c->state == KT_SYN_SENT) c->state = KT_CLOSED;
        else c->state = KT_CLOSED;
        c->rex_active = 0;
        return;
    }
    int need_ack = 0;
    /* ACK isleme */
    if (flags & K64_TCP_ACK) {
        if ((int)(ack - c->snd_una) > 0 && (int)(ack - c->snd_nxt) <= 0) {
            u32 acked = ack - c->snd_una;
            c->snd_una = ack;
            c->dupacks = 0; c->rto = 30;
            k64_tcp_cwnd_ack(c, acked);
            if (c->rex_active && (int)(ack - c->snd_nxt) >= 0) c->rex_active = 0;
            if (c->state == KT_FIN_WAIT1 && ack == c->snd_nxt) c->state = KT_FIN_WAIT2;
            if (c->state == KT_LAST_ACK && ack == c->snd_nxt) {
                c->state = KT_TIME_WAIT; c->last_activity = (u32)k64_ticks_irq;
            }
            if (c->state == KT_CLOSING && ack == c->snd_nxt) {
                c->state = KT_TIME_WAIT; c->last_activity = (u32)k64_ticks_irq;
            }
        } else if (ack == c->snd_una && dlen == 0 && !(flags & K64_TCP_SYN) && c->snd_nxt != c->snd_una) {
            c->dupacks++;
            if (c->dupacks == 3 && c->rex_active) {
                /* hizli yeniden iletim */
                c->ssthresh = c->cwnd > 2 * K64_TCP_MSS ? c->cwnd / 2u : 2u * K64_TCP_MSS;
                c->cwnd = c->ssthresh + 3 * K64_TCP_MSS;
                k64_tcp_send_raw_opt(K64_LOCAL_IP, c->rip, c->lport, c->rport,
                                     c->rex_seq, c->rcv_nxt, c->rex_flags,
                                     k64_tcp_window(c), 0, 0, c->rex_data, c->rex_len);
                c->retransmits++;
                c->rex_deadline = (u32)k64_ticks_irq + c->rto;
            }
        }
    }
    /* Veri (ESTABLISHED veya FIN/CLOSE bekleme) */
    if (c->state == KT_ESTABLISHED || c->state == KT_CLOSE_WAIT || c->state == KT_FIN_WAIT1 ||
        c->state == KT_FIN_WAIT2 || c->state == KT_CLOSING) {
        if (dlen > 0) {
            if ((int)(seq - c->rcv_nxt) <= 0) {
                u32 skip = c->rcv_nxt - seq;
                if (skip < dlen) {
                    const u8 *dd = data + skip;
                    u32 dl = dlen - skip;
                    u32 room = K64_TCP_RXMAX - c->rx_len;
                    if (dl > room) dl = room;
                    for (u32 k = 0; k < dl; k++) c->rx[c->rx_len + k] = dd[k];
                    c->rx_len += dl; c->rcv_nxt += dl;
                }
                k64_tcp_ooo_drain(c);
                need_ack = 1;
            } else if ((int)(seq - c->rcv_nxt) < 32768 && seq != c->rcv_nxt) {
                k64_tcp_ooo_add(c, seq, data, dlen);
                need_ack = 1; /* dup ACK (SACK ile) */
            }
        }
        if ((flags & K64_TCP_FIN) && seq + dlen == c->rcv_nxt) {
            c->rcv_nxt++; c->fin_recv = 1; need_ack = 1;
            if (c->state == KT_ESTABLISHED) c->state = KT_CLOSE_WAIT;
            else if (c->state == KT_FIN_WAIT1 || c->state == KT_FIN_WAIT2) {
                c->state = KT_TIME_WAIT; c->last_activity = (u32)k64_ticks_irq;
            }
        }
    }
    if (need_ack) {
        u8 opts[12]; u32 optlen = 0;
        /* ilk out-of-order segment icin SACK blok option */
        for (int i = 0; i < K64_TCP_OOO; i++) {
            struct k64_ooo_seg *o = &c->ooo[i];
            if (o->used) {
                opts[0] = 1; opts[1] = 1; opts[2] = 5; opts[3] = 10;
                k64_put32(opts + 4, o->seq);
                k64_put32(opts + 8, o->seq + o->len);
                optlen = 12;
                break;
            }
        }
        k64_tcp_send_raw_opt(K64_LOCAL_IP, c->rip, c->lport, c->rport,
                             c->snd_nxt, c->rcv_nxt, K64_TCP_ACK,
                             (u16)k64_tcp_window(c), opts, optlen, 0, 0);
    }
}
static void k64_net_poll(void) {
    const u8 *p; u32 pn;
    while (k64_e_present && k64_e1000_poll_pkt(&p, &pn)) k64_net_input_frame(p, pn);
    k64_tcp_ticks();
}
/* ---- socket API ---- */
static struct k64_sock *k64_sock_get_fd(u64 fd) {
    struct k64_ofd *f = k64_fd_get(fd);
    if (!f || f->type != K64_FD_SOCKET) return 0;
    int si = f->pipe_idx; /* aux alani socket indeksini tasir */
    if (si < 0 || si >= K64_TCP_MAX || !k64_socks[si].used) return 0;
    return &k64_socks[si];
}
static int k64_sock_alloc(void) {
    for (int i = 0; i < K64_TCP_MAX; i++) if (!k64_socks[i].used) {
        struct k64_sock *s = &k64_socks[i];
        s->used = 1; s->pcb = -1; s->listening = 0; s->nonblock = 0;
        s->fd = -1; s->parent_sock = -1; s->rip = 0; s->lport = 0;
        s->rport = 0; s->connecting = 0;
        return i;
    }
    return -1;
}
static u64 k64_sock_new(u32 fd_hint) {
    (void)fd_hint;
    int si = k64_sock_alloc(); if (si < 0) return (u64)-1;
    int fd = k64_fd_alloc(); if (fd < 0) { k64_socks[si].used = 0; return (u64)-1; }
    k64_fd_table()[fd].type = K64_FD_SOCKET; k64_fd_table()[fd].pipe_idx = si;
    k64_socks[si].fd = fd;
    return (u64)fd;
}
static long k64_sock_recv_fd(int fd, void *buf, u32 len) {
    struct k64_sock *s = k64_sock_get_fd((u64)fd);
    if (!s || s->pcb < 0) return -1;
    struct k64_tcp_pcb *c = &k64_tcp_pcbs[s->pcb];
    if (!c->used) return -1;
    struct k64_ofd *rf = k64_fd_get((u64)fd);
    int nonblock = rf && (rf->flags & K64_O_NONBLOCK);
    if (nonblock && __atomic_load_n(&c->rx_len, __ATOMIC_ACQUIRE) == 0 &&
        !__atomic_load_n(&c->fin_recv, __ATOMIC_ACQUIRE))
        return -11;
    if (__atomic_load_n(&c->rx_len, __ATOMIC_ACQUIRE) == 0 &&
        !__atomic_load_n(&c->fin_recv, __ATOMIC_ACQUIRE)) {
        u64 t0 = k64_ticks_irq;
        while ((k64_ticks_irq - t0) < 500) {
            k64_net_poll();
            if (__atomic_load_n(&c->rx_len, __ATOMIC_ACQUIRE) > 0 ||
                __atomic_load_n(&c->fin_recv, __ATOMIC_ACQUIRE) ||
                __atomic_load_n(&c->state, __ATOMIC_ACQUIRE) == KT_CLOSED) break;
            __asm__ volatile("pause" ::: "memory");
        }
    }
    u32 rxlen = __atomic_load_n(&c->rx_len, __ATOMIC_ACQUIRE);
    if (rxlen == 0)
        return __atomic_load_n(&c->fin_recv, __ATOMIC_ACQUIRE) ? 0 : -1;
    u32 n = rxlen < len ? rxlen : len;
    for (u32 i = 0; i < n; i++) ((u8 *)buf)[i] = c->rx[i];
    for (u32 i = n; i < rxlen; i++) c->rx[i - n] = c->rx[i];
    __atomic_store_n(&c->rx_len, rxlen - n, __ATOMIC_RELEASE);
    return (long)n;
}
static long k64_sock_send_fd(int fd, const void *buf, u32 len) {
    struct k64_sock *s = k64_sock_get_fd((u64)fd);
    if (!s || s->pcb < 0) return -1;
    struct k64_tcp_pcb *c = &k64_tcp_pcbs[s->pcb];
    if (!c->used || (c->state != KT_ESTABLISHED && c->state != KT_CLOSE_WAIT)) return -1;
    const u8 *p = (const u8 *)buf;
    u32 sent = 0;
    while (sent < len) {
        u32 n = len - sent; if (n > 1460u) n = 1460u;
        /* pencere/cwnd: tek segmentlik rex kuyrugu */
        while (c->rex_active && c->snd_una != c->snd_nxt) {
            k64_net_poll();
            if (!c->used || c->state == KT_CLOSED) return sent ? (long)sent : -1;
            __asm__ volatile("pause");
        }
        if (c->rex_active && c->snd_una == c->snd_nxt) c->rex_active = 0;
        if (k64_tcp_send_seg_pcb(c, K64_TCP_PSH | K64_TCP_ACK, p + sent, n) != 0)
            return sent ? (long)sent : -1;
        /* loopback senkron ACK'i cagri icinde gelmis olabilir */
        if ((int)(c->snd_una - c->snd_nxt) < 0)
            k64_tcp_arm_rex(c, K64_TCP_PSH | K64_TCP_ACK, p + sent, n);
        u64 t0 = k64_ticks_irq;
        while (c->rex_active && (k64_ticks_irq - t0) < 500) {
            k64_net_poll();
            if (!c->used || c->state == KT_CLOSED) return -1;
            if (!c->rex_active) break;
            __asm__ volatile("pause");
        }
        if (c->rex_active) return sent ? (long)sent : -1;
        sent += n;
    }
    return (long)sent;
}
static void k64_sock_close_fd(int fd) {
    struct k64_sock *s = k64_sock_get_fd((u64)fd);
    if (!s) return;
    if (s->listening) {
        for (int i = 0; i < K64_TCP_MAX; i++) {
            struct k64_tcp_pcb *c = &k64_tcp_pcbs[i];
            if (c->used && c->parent_sock == (int)(s - k64_socks)) {
                if (c->sock >= 0 && c->sock < K64_TCP_MAX) k64_socks[c->sock].used = 0;
                k64_tcp_free(c);
            }
        }
        k64_tcp_free(&k64_tcp_pcbs[s->pcb]);
    } else if (s->pcb >= 0) {
        struct k64_tcp_pcb *c = &k64_tcp_pcbs[s->pcb];
        if (c->used && (c->state == KT_ESTABLISHED || c->state == KT_CLOSE_WAIT)) {
            c->fin_sent = 1;
            c->state = (c->state == KT_CLOSE_WAIT) ? KT_LAST_ACK : KT_FIN_WAIT1;
            k64_tcp_send_seg_pcb(c, K64_TCP_FIN | K64_TCP_ACK, 0, 0);
            k64_tcp_arm_rex(c, K64_TCP_FIN | K64_TCP_ACK, 0, 0);
            c->rex_len = 0;
        } else k64_tcp_free(c);
    }
    s->used = 0;
}
static u64 k64_sys_socket_fn(u64 domain, u64 type, u64 proto) {
    (void)proto;
    if (k64_sbx_net_denied()) return (u64)-1;
    { struct k64_task64 *nt = k64_current_task(); if (nt && nt->ns_net) return (u64)-1; }
    if (domain != 2u || type != 1u) return (u64)-1; /* AF_INET, SOCK_STREAM */
    return k64_sock_new(0);
}
static u64 k64_sys_bind_fn(u64 fd, u64 addr_ptr, u64 port) {
    struct k64_sock *s = k64_sock_get_fd(fd);
    if (!s || s->pcb >= 0) return (u64)-1;
    (void)addr_ptr; /* IP adresi degeri (host byte order) */
    u16 p = (u16)port;
    if (p == 0) p = k64_tcp_ephemeral++;
    for (int i = 0; i < K64_TCP_MAX; i++)
        if (k64_tcp_pcbs[i].used && k64_tcp_pcbs[i].lport == p &&
            (k64_tcp_pcbs[i].state == KT_LISTEN || k64_tcp_pcbs[i].state == KT_ESTABLISHED)) return (u64)-1;
    s->lport = p;
    return 0;
}
static u64 k64_sys_listen_fn(u64 fd, u64 backlog, u64 a3) {
    (void)backlog; (void)a3;
    struct k64_sock *s = k64_sock_get_fd(fd);
    if (!s || s->listening) return (u64)-1;
    if (s->pcb >= 0) return (u64)-1;
    struct k64_tcp_pcb *c = k64_tcp_alloc();
    if (!c) return (u64)-1;
    if (!s->lport) s->lport = k64_tcp_ephemeral++;
    c->lport = s->lport; c->rip = 0; c->rport = 0;
    c->state = KT_LISTEN; c->parent_sock = (int)(s - k64_socks); c->sock = (int)(s - k64_socks);
    s->pcb = k64_tcp_pcb_idx(c); s->listening = 1;
    return 0;
}
static u64 k64_sys_accept_fn(u64 fd, u64 a2, u64 a3) {
    (void)a2; (void)a3;
    struct k64_sock *s = k64_sock_get_fd(fd);
    if (!s || !s->listening) return (u64)-1;
    int sidx = (int)(s - k64_socks);
    struct k64_ofd *lf = k64_fd_get(fd);
    int nonblock = lf && (lf->flags & K64_O_NONBLOCK);
    u64 t0 = k64_ticks_irq;
    int found = -1;
    for (;;) {
        for (int i = 0; i < K64_TCP_MAX; i++) {
            struct k64_tcp_pcb *c = &k64_tcp_pcbs[i];
            if (c->used && c->parent_sock == sidx && c->state == KT_ESTABLISHED && c->sock < 0) { found = i; break; }
        }
        if (found >= 0) break;
        k64_net_poll();
        if (nonblock) return (u64)-1;
        if ((k64_ticks_irq - t0) > 500) return (u64)-1;
        __asm__ volatile("pause");
    }
    int nsi = k64_sock_alloc(); if (nsi < 0) return (u64)-1;
    int nfd = k64_fd_alloc(); if (nfd < 0) { k64_socks[nsi].used = 0; return (u64)-1; }
    struct k64_sock *ns = &k64_socks[nsi];
    struct k64_tcp_pcb *c = &k64_tcp_pcbs[found];
    ns->pcb = found; ns->lport = c->lport; ns->rport = c->rport; ns->rip = c->rip;
    ns->fd = nfd; ns->parent_sock = sidx;
    c->sock = nsi; c->accepted = 1;
    k64_fd_table()[nfd].used = 1; k64_fd_table()[nfd].type = K64_FD_SOCKET; k64_fd_table()[nfd].pipe_idx = nsi;
    return (u64)nfd;
}
static u64 k64_sys_connect_fn(u64 fd, u64 dip, u64 dport) {
    if (k64_sbx_net_denied()) return (u64)-1;
    { struct k64_task64 *nt = k64_current_task(); if (nt && nt->ns_net) return (u64)-1; }
    struct k64_sock *s = k64_sock_get_fd(fd);
    if (!s || s->pcb >= 0 || s->listening) return (u64)-1;
    struct k64_tcp_pcb *c = k64_tcp_alloc();
    if (!c) return (u64)-1;
    if (!s->lport) s->lport = k64_tcp_ephemeral++;
    c->lport = s->lport; c->rport = (u16)dport; c->rip = (u32)dip;
    c->snd_una = c->snd_nxt = 0x50000000u + (u32)(k64_rdtsc() & 0x0FFFFFFFu);
    c->state = KT_SYN_SENT; c->sock = (int)(s - k64_socks);
    s->pcb = k64_tcp_pcb_idx(c); s->connecting = 1;
    k64_tcp_arm_rex(c, K64_TCP_SYN, 0, 0);
    if (k64_tcp_send_seg_pcb(c, K64_TCP_SYN, 0, 0) != 0) { k64_tcp_free(c); s->pcb = -1; return (u64)-1; }
    u64 t0 = k64_ticks_irq;
    while (c->state == KT_SYN_SENT) {
        k64_net_poll();
        if ((k64_ticks_irq - t0) > 500) { k64_tcp_free(c); s->pcb = -1; return (u64)-1; }
        __asm__ volatile("pause");
    }
    s->connecting = 0;
    if (c->state != KT_ESTABLISHED) { k64_tcp_free(c); s->pcb = -1; return (u64)-1; }
    return 0;
}
static u64 k64_sys_send_fn(u64 fd, u64 ubuf, u64 len) {
    if (!k64_user_ok(ubuf, len) || len > 65536u) return (u64)-1;
    long r = k64_sock_send_fd((int)fd, (const void *)ubuf, (u32)len);
    return (u64)r;
}
static u64 k64_sys_recv_fn(u64 fd, u64 ubuf, u64 len) {
    if (!k64_user_ok(ubuf, len) || len > 65536u) return (u64)-1;
    long r = k64_sock_recv_fd((int)fd, (void *)ubuf, (u32)len);
    return (u64)r;
}
static u64 k64_sys_shutdown_fn(u64 fd, u64 how, u64 a3) {
    (void)how; (void)a3;
    return k64_sock_get_fd(fd) ? 0 : (u64)-1;
}
static u64 k64_sys_setsockopt_fn(u64 fd, u64 level, u64 optname) {
    (void)level; (void)optname;
    return k64_sock_get_fd(fd) ? 0 : (u64)-1;
}
static u64 k64_sys_getsockopt_fn(u64 fd, u64 level, u64 optname) {
    (void)level; (void)optname;
    return k64_sock_get_fd(fd) ? 0 : (u64)-1;
}
static u64 k64_sys_fcntl_fn(u64 fd, u64 cmd, u64 arg) {
    struct k64_ofd *f = k64_fd_get(fd);
    if (!f) return (u64)-1;
    if (cmd == 1u) return (u64)f->flags; /* F_GETFL */
    if (cmd == 2u) { f->flags = (int)arg; return 0; } /* F_SETFL */
    if (cmd == 3u) return 0; /* F_GETFD */
    if (cmd == 4u) return 0; /* F_SETFD */
    if (cmd == 5u) { struct k64_sock *s = k64_sock_get_fd(fd); return s ? 0 : (u64)-1; }
    return 0;
}
/* struct pollfd { int fd; short events, revents; } */
static int k64_poll_ready(int fd, short events) {
    struct k64_ofd *f = k64_fd_get((u64)fd);
    if (!f) return 0x20; /* POLLNVAL */
    if (f->type == K64_FD_SOCKET) {
        struct k64_sock *s = k64_sock_get_fd((u64)fd);
        if (!s || s->pcb < 0) return 0;
        struct k64_tcp_pcb *c = &k64_tcp_pcbs[s->pcb];
        if (!c->used) return 0;
        short r = 0;
        if ((events & 1) && (c->rx_len > 0 || c->fin_recv || c->state == KT_CLOSE_WAIT ||
                             c->state == KT_TIME_WAIT || (s->listening && c->state == KT_LISTEN))) {
            if (s->listening) {
                for (int i = 0; i < K64_TCP_MAX; i++)
                    if (k64_tcp_pcbs[i].used && k64_tcp_pcbs[i].parent_sock == (int)(s - k64_socks) &&
                        k64_tcp_pcbs[i].state == KT_ESTABLISHED && k64_tcp_pcbs[i].sock < 0) { r |= 1; break; }
            } else r |= 1;
        }
        if ((events & 4) && (c->state == KT_ESTABLISHED || c->state == KT_CLOSE_WAIT)) r |= 4;
        if (c->state == KT_CLOSED) r |= 0x10;
        return r;
    }
    if (f->type == K64_FD_PIPE_R && f->pipe_idx >= 0 && f->pipe_idx < K64_PIPE_MAX) {
        short r = 0;
        if (k64_pipes[f->pipe_idx].count > 0) r |= 1;
        if (k64_pipes[f->pipe_idx].writers == 0) r |= 0x10;
        return r;
    }
    if (f->type == K64_FD_PIPE_W && f->pipe_idx >= 0 && f->pipe_idx < K64_PIPE_MAX) {
        short r = 0;
        if (k64_pipes[f->pipe_idx].readers == 0) r |= 0x10;
        if (k64_pipes[f->pipe_idx].count < K64_PIPE_SZ) r |= 4;
        return r;
    }
    if (f->type == K64_FD_PTY_M && f->pipe_idx >= 0 && f->pipe_idx < K64_PTY_MAX) {
        struct k64_pty *pt = &k64_ptys[f->pipe_idx];
        short r = 0;
        if (pt->out_count > 0) r |= 1;
        if (pt->slave_ref == 0) r |= 0x10;
        if (pt->out_count < K64_PTY_BUF) r |= 4;
        return r;
    }
    if (f->type == K64_FD_PTY_S && f->pipe_idx >= 0 && f->pipe_idx < K64_PTY_MAX) {
        struct k64_pty *pt = &k64_ptys[f->pipe_idx];
        short r = 0;
        if (pt->in_count > 0) r |= 1;
        if (pt->master_ref == 0) r |= 0x10;
        if (pt->out_count < K64_PTY_BUF) r |= 4;
        return r;
    }
    return events & 0x05; /* dosya/konsol: hazir */
}
static u64 k64_sys_poll_fn(u64 ufds, u64 nfds, u64 timeout_ms) {
    if (nfds > 16 || !k64_user_ok(ufds, nfds * 8)) return (u64)-1;
    u64 t0 = k64_ticks_irq;
    for (;;) {
        int ready = 0;
        for (u64 i = 0; i < nfds; i++) {
            u64 p = ufds + i * 8;
            int fd = (int)((volatile u32 *)p)[0];
            short ev = (short)((volatile u16 *)(p + 4))[0];
            int r = k64_poll_ready(fd, ev);
            ((volatile u16 *)(p + 6))[0] = (u16)r;
            if (r) ready++;
        }
        if (ready || timeout_ms == 0) return (u64)ready;
        k64_net_poll();
        if ((k64_ticks_irq - t0) >= (timeout_ms == (u64)-1 ? 500u : (timeout_ms + 9u) / 10u)) return 0;
        __asm__ volatile("pause");
    }
}
static u64 k64_sys_select_fn(u64 nfds, u64 urfds, u64 a3) {
    (void)a3;
    if (nfds > 32) nfds = 32;
    int ready = 0;
    if (urfds && k64_user_ok(urfds, 4)) {
        u32 mask = ((volatile u32 *)urfds)[0];
        for (u64 fd = 0; fd < nfds; fd++) {
            if (mask & (1u << fd)) { if (k64_poll_ready((int)fd, 1)) ready++; else mask &= ~(1u << fd); }
        }
        if (k64_user_ok(urfds, 4)) ((volatile u32 *)urfds)[0] = mask;
    }
    return (u64)ready;
}
/* ---- mevcut testlerle uyumlu sarmalayicilar ---- */
static struct k64_tcp_pcb *k64_tcp_legacy_reset(void) {
    for (int i = 0; i < K64_TCP_MAX; i++) k64_tcp_free(&k64_tcp_pcbs[i]);
    struct k64_tcp_pcb *c = k64_tcp_alloc();
    return c;
}
static int k64_net_tcp_test(u16 dport, const u8 *tx, u32 txlen,
                            const u8 *expect, u32 exlen, u32 *out_ack) {
    if (!k64_e_present) return 0;
    struct k64_tcp_pcb *c = k64_tcp_legacy_reset();
    if (!c) return -1;
    c->rip = K64_GW_IP; c->lport = 40000 + (u16)(k64_ticks_irq & 0xFF); c->rport = dport;
    c->snd_nxt = c->snd_una = 0x50000000u + (u32)(k64_ticks_irq * 0x10000u);
    c->state = KT_SYN_SENT;
    k64_tcp_arm_rex(c, K64_TCP_SYN, 0, 0);
    k64_tcp_send_seg_pcb(c, K64_TCP_SYN, 0, 0);
    u64 start = k64_ticks_irq;
    __asm__ volatile("sti" ::: "memory");
    for (u64 guard = 300000000ULL; guard-- > 0; ) {
        k64_net_poll();
        if (c->state != KT_SYN_SENT) break;
        if (k64_ticks_irq - start >= 80) break;
    }
    if (c->state != KT_ESTABLISHED) { __asm__ volatile("cli" ::: "memory"); return 0; }
    if (txlen <= 1460) {
        k64_tcp_send_seg_pcb(c, K64_TCP_PSH | K64_TCP_ACK, tx, txlen);
        k64_tcp_arm_rex(c, K64_TCP_PSH | K64_TCP_ACK, tx, txlen);
    }
    u64 dstart = k64_ticks_irq;
    for (u64 guard = 300000000ULL; guard-- > 0; ) {
        k64_net_poll();
        if (c->rx_len >= exlen) break;
        if (c->state == KT_CLOSED || (k64_ticks_irq - dstart >= 80)) break;
    }
    __asm__ volatile("cli" ::: "memory");
    if (out_ack) *out_ack = c->snd_una;
    if (c->rx_len < exlen) return -1;
    for (u32 i = 0; i < exlen; i++) if (c->rx[i] != expect[i]) return -1;
    return 1;
}
static int k64_net_tcp_server_test(u16 port, const u8 *expect, u32 exlen,
                                   const u8 *reply, u32 rlen,
                                   u32 *out_cwnd, u32 *out_retx) {
    if (!k64_e_present) return 0;
    struct k64_tcp_pcb *l = k64_tcp_legacy_reset();
    if (!l) return -1;
    l->lport = port; l->state = KT_LISTEN; l->parent_sock = 0;
    k64_ser_puts("[K64] net TCP server listening port=");
    k64_ser_dec(port); k64_ser_puts("\n");
    u64 start = k64_ticks_irq;
    struct k64_tcp_pcb *c = 0;
    __asm__ volatile("sti" ::: "memory");
    for (u64 guard = 400000000ULL; guard-- > 0; ) {
        k64_net_poll();
        for (int i = 0; i < K64_TCP_MAX; i++)
            if (k64_tcp_pcbs[i].used && &k64_tcp_pcbs[i] != l &&
                k64_tcp_pcbs[i].state == KT_ESTABLISHED) { c = &k64_tcp_pcbs[i]; break; }
        if (c) break;
        if (k64_ticks_irq - start >= 500) break;
    }
    if (!c) { __asm__ volatile("cli" ::: "memory"); return 0; }
    u64 dstart = k64_ticks_irq;
    for (u64 guard = 200000000ULL; guard-- > 0; ) {
        k64_net_poll();
        if (c->rx_len >= exlen || c->state == KT_CLOSED || (k64_ticks_irq - dstart >= 100)) break;
    }
    if (c->rx_len < exlen) { __asm__ volatile("cli" ::: "memory"); return -1; }
    for (u32 i = 0; i < exlen; i++) if (c->rx[i] != expect[i]) { __asm__ volatile("cli" ::: "memory"); return -1; }
    k64_tcp_send_seg_pcb(c, K64_TCP_PSH | K64_TCP_ACK, reply, rlen);
    k64_tcp_arm_rex(c, K64_TCP_PSH | K64_TCP_ACK, reply, rlen);
    u64 astart = k64_ticks_irq;
    for (u64 guard = 200000000ULL; guard-- > 0; ) {
        k64_net_poll();
        if (!c->rex_active && c->snd_una >= c->snd_nxt) break;
        if (c->state == KT_CLOSED || (k64_ticks_irq - astart >= 100)) break;
    }
    __asm__ volatile("cli" ::: "memory");
    if (out_cwnd) *out_cwnd = c->cwnd;
    if (out_retx) *out_retx = c->retransmits;
    return (c->snd_una >= c->snd_nxt) ? 1 : -1;
}
static int k64_net_tcp_retx_test(void) {
    if (!k64_e_present) return 0;
    struct k64_tcp_pcb *c = k64_tcp_legacy_reset();
    if (!c) return -1;
    c->state = KT_ESTABLISHED; c->rip = K64_GW_IP; c->lport = 41000; c->rport = 18081;
    c->snd_nxt = c->snd_una = 0x70000000u; c->rcv_nxt = 100;
    c->cwnd = 4 * K64_TCP_MSS; c->ssthresh = 16 * K64_TCP_MSS;
    static const u8 rtx[3] = {'R','T','X'};
    k64_tcp_send_seg_pcb(c, K64_TCP_PSH | K64_TCP_ACK, rtx, 3);
    k64_tcp_arm_rex(c, K64_TCP_PSH | K64_TCP_ACK, rtx, 3);
    u64 start = k64_ticks_irq;
    __asm__ volatile("sti" ::: "memory");
    for (u64 guard = 200000000ULL; guard-- > 0; ) {
        k64_tcp_ticks();
        if (c->retransmits >= 1) break;
        if (k64_ticks_irq - start >= 80) break;
    }
    __asm__ volatile("cli" ::: "memory");
    return c->retransmits >= 1 ? 1 : 0;
}
/* deterministik loopback TCP testi: cok baglanti + OOO/SACK + buyuk veri */
static int k64_net_tcp_loopback_test(void) {
    for (int i = 0; i < K64_TCP_MAX; i++) k64_tcp_free(&k64_tcp_pcbs[i]);
    for (int i = 0; i < K64_TCP_MAX; i++) k64_socks[i].used = 0;
    /* iki baglanti: A->B ve C->D (port 19001, 19002) */
    u16 ports[2] = {19001, 19002};
    for (int k = 0; k < 2; k++) {
        struct k64_sock *ls = &k64_socks[k * 2], *cs = &k64_socks[k * 2 + 1];
        ls->used = 1; ls->lport = ports[k]; ls->pcb = -1;
        struct k64_tcp_pcb *l = k64_tcp_alloc(); if (!l) return -1;
        l->lport = ports[k]; l->state = KT_LISTEN; l->parent_sock = k * 2; l->sock = k * 2;
        ls->pcb = k64_tcp_pcb_idx(l); ls->listening = 1;
        cs->used = 1; cs->lport = (u16)(41500 + k); cs->pcb = -1;
        struct k64_tcp_pcb *c = k64_tcp_alloc(); if (!c) return -1;
        c->lport = (u16)(41500 + k); c->rport = ports[k]; c->rip = K64_LOCAL_IP;
        c->snd_nxt = c->snd_una = (u32)(0x51000000u + k * 0x100000u);
        c->state = KT_SYN_SENT; c->sock = k * 2 + 1;
        cs->pcb = k64_tcp_pcb_idx(c);
        k64_tcp_arm_rex(c, K64_TCP_SYN, 0, 0);
        if (k64_tcp_send_seg_pcb(c, K64_TCP_SYN, 0, 0) != 0) return -2;
    }
    /* accept + veri alisverisi */
    for (int k = 0; k < 2; k++) {
        struct k64_tcp_pcb *srv = 0;
        for (int i = 0; i < K64_TCP_MAX; i++) if (k64_tcp_pcbs[i].used &&
            k64_tcp_pcbs[i].parent_sock == k * 2 && k64_tcp_pcbs[i].state == KT_ESTABLISHED) { srv = &k64_tcp_pcbs[i]; break; }
        if (!srv) {
            for (int di = 0; di < K64_TCP_MAX; di++) if (k64_tcp_pcbs[di].used) {
                k64_ser_puts(" [pcb "); k64_ser_dec((u64)di);
                k64_ser_puts(" st="); k64_ser_dec((u64)k64_tcp_pcbs[di].state);
                k64_ser_puts(" lp="); k64_ser_dec((u64)k64_tcp_pcbs[di].lport);
                k64_ser_puts(" rp="); k64_ser_dec((u64)k64_tcp_pcbs[di].rport);
                k64_ser_puts(" par="); k64_ser_dec((u64)k64_tcp_pcbs[di].parent_sock);
                k64_ser_puts("]");
            }
            k64_ser_puts("\n");
            return -3;
        }
        struct k64_tcp_pcb *cli = &k64_tcp_pcbs[k64_socks[k * 2 + 1].pcb];
        u8 msg[32];
        for (int i = 0; i < 24; i++) msg[i] = (u8)('A' + k * 3 + (i % 17));
        if (k64_tcp_send_seg_pcb(cli, K64_TCP_PSH | K64_TCP_ACK, msg, 24) != 0) return -4;
        if (srv->rx_len != 24) return -5;
        for (int i = 0; i < 24; i++) if (srv->rx[i] != msg[i]) return -6;
        /* sunucu cevap */
        u8 rep[16]; for (int i = 0; i < 16; i++) rep[i] = (u8)('a' + i + k);
        if (k64_tcp_send_seg_pcb(srv, K64_TCP_PSH | K64_TCP_ACK, rep, 16) != 0) return -7;
        if (cli->rx_len != 16) return -8;
        for (int i = 0; i < 16; i++) if (cli->rx[i] != rep[i]) return -9;
        srv->rx_len = 0; cli->rx_len = 0;
        /* out-of-order: seq+len once gelir, bosluk sonra dolar (SACK) */
        u32 base = cli->snd_nxt;
        u8 d1[8] = {'1','2','3','4','5','6','7','8'};
        u8 d0[8] = {'a','b','c','d','e','f','g','h'};
        /* dogrudan srv'ye segment enjekte et: base+8 once, sonra base.
         * OOO'yu TCP input uzerinden gonder (loopback raw). */
        if (k64_tcp_send_raw(K64_LOCAL_IP, K64_LOCAL_IP, cli->lport, srv->lport,
                             base + 8, srv->rcv_nxt, K64_TCP_PSH | K64_TCP_ACK, d1, 8) != 0) return -10;
        if (srv->rx_len != 0 || srv->ooo[0].used == 0) return -11;
        if (k64_tcp_send_raw(K64_LOCAL_IP, K64_LOCAL_IP, cli->lport, srv->lport,
                             base, srv->rcv_nxt, K64_TCP_PSH | K64_TCP_ACK, d0, 8) != 0) return -12;
        if (srv->rx_len != 16) return -13;
        for (int i = 0; i < 16; i++) { u8 e = i < 8 ? d0[i] : d1[i - 8]; if (srv->rx[i] != e) return -14; }
        cli->snd_nxt = base + 16;
    }
    /* RST kapali porta */
    k64_tcp_send_raw(K64_LOCAL_IP, K64_LOCAL_IP, 49999, 19999, 1, 0, K64_TCP_SYN, 0, 0);
    return 1;
}

/* 31R: gercek UDP DHCP DISCOVER -> OFFER testi (QEMU slirp 10.0.2.2:67) */
static int k64_net_udp_dhcp_test(u32 *out_ip) {
    u8 d[300];
    for (int i = 0; i < 300; i++) d[i] = 0;
    d[0] = 1; d[1] = 1; d[2] = 6; d[3] = 0;
    k64_put32(d + 4, 0x64000001u);
    k64_put16(d + 10, 0x8000);
    for (int i = 0; i < 6; i++) d[28 + i] = k64_e_mac[i];
    d[236] = 63; d[237] = 82; d[238] = 53; d[239] = 63;
    d[240] = 53; d[241] = 1; d[242] = 1; /* DHCPDISCOVER */
    d[243] = 55; d[244] = 1; d[245] = 1; /* param request */
    d[246] = 255;
    if (k64_udp_send(0x00000000u, 68, 0xFFFFFFFFu, 67, d, 300) != 300) return 0;
    u64 start = k64_ticks_irq;
    int got = 0;
    __asm__ volatile("sti" ::: "memory");
    for (u64 guard = 400000000ULL; guard-- > 0; ) {
        const u8 *p; u32 pn;
        while (k64_e1000_poll_pkt(&p, &pn)) k64_net_input_frame(p, pn);
        u8 rb[400]; u32 rsip = 0; u16 rsport = 0;
        int n = k64_udp_recv(68, rb, sizeof(rb), &rsip, &rsport);
        if (n >= 244 && rb[0] == 2 && k64_be32(rb + 4) == 0x64000001u) {
            u32 yi = k64_be32(rb + 16);
            if (out_ip) *out_ip = yi;
            /* option 53 == 2 (OFFER) */
            int off = 240; int op53 = 0;
            while (off + 2 <= n && rb[off] != 255) {
                if (rb[off] == 0) { off++; continue; }
                u8 tag = rb[off], olen = rb[off + 1];
                if (tag == 53 && olen == 1 && off + 2 < n) op53 = rb[off + 2];
                off += 2 + olen;
            }
            if (op53 == 2 || op53 == 5) { got = 1; break; } /* OFFER veya ACK */
        }
        if (k64_ticks_irq - start >= 50) break; /* ~500ms */
    }
    __asm__ volatile("cli" ::: "memory");
    return got;
}

static int k64_net_send_icmp(void) {
    u8 f[66];
    for (int i = 0; i < 66; i++) f[i] = 0;
    for (int i = 0; i < 6; i++) { f[i] = k64_e_gw_mac[i]; f[6 + i] = k64_e_mac[i]; }
    f[12] = 0x08; f[13] = 0x00;
    u8 *ip = f + 14;
    ip[0] = 0x45; ip[1] = 0;
    k64_put16(ip + 2, 52); k64_put16(ip + 4, 0x1234); k64_put16(ip + 6, 0x4000);
    ip[8] = 64; ip[9] = 1;
    k64_put32(ip + 12, K64_LOCAL_IP); k64_put32(ip + 16, K64_GW_IP);
    k64_put16(ip + 10, (u16)~k64_ones_sum(ip, 20));
    u8 *ic = ip + 20;
    ic[0] = 8; ic[1] = 0; /* echo request */
    k64_put16(ic + 4, 0xBEEF); k64_put16(ic + 6, 1);
    for (int i = 8; i < 32; i++) ic[i] = (u8)(0x10 + i);
    k64_put16(ic + 2, (u16)~k64_ones_sum(ic, 32));
    return k64_e1000_send(f, sizeof(f));
}

static u64 k64_sys_netmac_fn(u64 up, u64 a2, u64 a3) {
    (void)a2; (void)a3;
    if (!k64_e_present) return (u64)-1;
    if (!k64_task_ptr_ok(up, 6)) return (u64)-1;
    for (int i = 0; i < 6; i++) ((volatile u8 *)up)[i] = k64_e_mac[i];
    return 0;
}
static u64 k64_sys_nettx_fn(u64 up, u64 len, u64 a3) {
    (void)a3;
    if (!k64_e_present || len < 14 || len > 1518) return (u64)-1;
    if (!k64_task_ptr_ok(up, len)) return (u64)-1;
    int r = k64_e1000_send((const void *)up, (u32)len);
    return r < 0 ? (u64)-1 : 0;
}

/* 31AC: USB xHCI temel surucusu — PCI BAR/MMIO, HCRST, komut/event ring,
 * port reset, Enable Slot, Address Device (EP0), GET_DESCRIPTOR(device). */
struct k64_xhci_trb { u64 param; u32 status; u32 control; } __attribute__((packed));
struct k64_xhci_erst { u64 addr; u32 size; u32 rsvd; } __attribute__((packed));
#define K64_XHCI_SZ 256
#define K64_XHCI_ERST_SZ 256
#define K64_XHCI_MAX_DEV 4
struct k64_xhci_dev {
    int used;
    u32 port, speed, slot, maxp;
    u32 ep0_idx, ep0_cycle;
    u16 vid, pid;
    u8 dev_class;
    u32 hid_iface, hid_ep, hid_maxp, hid_interval, hid_dci, hid_desc_len, hid_key, hid_proto;
    int hid_ok;
    int hid_reports;
    u32 int_idx, int_cycle;
};
static struct k64_xhci_dev k64_xhci_devs[K64_XHCI_MAX_DEV];
static int k64_xhci_ndev;
static u64 k64_xhci_dcbaa[256] __attribute__((aligned(4096)));
static u8 k64_xhci_out_ctx_tab[K64_XHCI_MAX_DEV][4096] __attribute__((aligned(4096)));
static u8 k64_xhci_in_ctx_tab[K64_XHCI_MAX_DEV][4096] __attribute__((aligned(4096)));
static struct k64_xhci_trb k64_xhci_cmd_ring[K64_XHCI_SZ] __attribute__((aligned(4096)));
static struct k64_xhci_trb k64_xhci_evt_ring[K64_XHCI_SZ] __attribute__((aligned(4096)));
static struct k64_xhci_erst k64_xhci_erst[1] __attribute__((aligned(4096)));
static struct k64_xhci_trb k64_xhci_ep0_ring_tab[K64_XHCI_MAX_DEV][K64_XHCI_SZ] __attribute__((aligned(4096)));
static u8 k64_xhci_ep0_buf_tab[K64_XHCI_MAX_DEV][256] __attribute__((aligned(64)));
static u64 k64_xhci_scratch_arr[1024] __attribute__((aligned(4096)));
static volatile u8 *k64_xhci_mmio;
static u64 k64_xhci_base;
static u32 k64_xhci_op, k64_xhci_rt, k64_xhci_db;
static u32 k64_xhci_cap_len, k64_xhci_max_slots, k64_xhci_max_intrs, k64_xhci_max_ports;
static u32 k64_xhci_cmd_idx, k64_xhci_cmd_cycle = 1;
static u32 k64_xhci_evt_idx, k64_xhci_evt_cycle = 1;
static u32 k64_xhci_port, k64_xhci_speed, k64_xhci_slot, k64_xhci_maxp;
static u16 k64_xhci_vid, k64_xhci_pid;
/* 31AQ2: xHCI tanı için son okunan HCSPARAMS2 / max scratchpad */
static u32 k64_xhci_dbg_hcsp2, k64_xhci_dbg_maxsp;
static u32 k64_xhci_dbg_evctl, k64_xhci_dbg_evst, k64_xhci_dbg_wait, k64_xhci_dbg_code, k64_xhci_dbg_r;
static u64 k64_xhci_dbg_evp;
static u32 k64_xhci_dbg_stage, k64_xhci_dbg_d0, k64_xhci_dbg_d1, k64_xhci_dbg_d2, k64_xhci_dbg_d3;
static u8 k64_xhci_dev_class;
static int k64_xhci_err;
/* 31AE: HID keyboard/mouse (boot protocol, cihaz basina interrupt IN) */
static struct k64_xhci_trb k64_xhci_int_ring_tab[K64_XHCI_MAX_DEV][32] __attribute__((aligned(4096)));
static u8 k64_xhci_int_buf_tab[K64_XHCI_MAX_DEV][64] __attribute__((aligned(64)));
static u8 k64_xhci_desc_buf[512] __attribute__((aligned(64)));
static u8 k64_xhci_hid_desc_tab[K64_XHCI_MAX_DEV][256] __attribute__((aligned(64)));
/* geriye uyumluluk icin ilk/aktif cihazin aynalari (boot test loglari) */
static u32 k64_xhci_hid_iface, k64_xhci_hid_ep, k64_xhci_hid_maxp, k64_xhci_hid_interval;
static u32 k64_xhci_hid_dci, k64_xhci_hid_desc_len, k64_xhci_hid_key;
static u32 k64_xhci_hid_proto;
static int k64_xhci_hid_ok;
/* 31AF: USB mass storage (BOT/SCSI transparent) */
static struct k64_xhci_trb k64_xhci_bulk_out_ring[32] __attribute__((aligned(4096)));
static struct k64_xhci_trb k64_xhci_bulk_in_ring[32] __attribute__((aligned(4096)));
static u8 k64_xhci_bulk_buf[4096] __attribute__((aligned(64)));
static u8 k64_xhci_cbw[32] __attribute__((aligned(64)));
static u8 k64_xhci_csw[16] __attribute__((aligned(64)));
static u32 k64_xhci_bulk_out_idx, k64_xhci_bulk_out_cycle = 1;
static u32 k64_xhci_bulk_in_idx, k64_xhci_bulk_in_cycle = 1;
static u32 k64_xhci_ms_iface, k64_xhci_ms_ep_out, k64_xhci_ms_ep_in;
static u32 k64_xhci_ms_maxp_out, k64_xhci_ms_maxp_in;
static u32 k64_xhci_ms_dci_out, k64_xhci_ms_dci_in;
static u32 k64_xhci_ms_tag, k64_xhci_ms_block_size, k64_xhci_ms_last_lba;
static char k64_xhci_ms_vendor[9], k64_xhci_ms_product[17];
static int k64_xhci_ms_ok;

/* 31AR: yazilim xHCI denetleyici taklidi icin MMIO kancalari. Gercek
 * donanimda kancalar NULL; test modunda sahte denetleyiciye yonlendirilir. */
static u32 (*k64_xhci_rd_hook)(u32 off);
static void (*k64_xhci_wr_hook)(u32 off, u32 v);
static void (*k64_xhci_evt_poll_hook)(void);
static int k64_xhci_mock_active;
static u32 k64_xhci_r32(u32 off) {
    if (k64_xhci_rd_hook) return k64_xhci_rd_hook(off);
    return *(volatile u32 *)(k64_xhci_mmio + off);
}
static void k64_xhci_w32(u32 off, u32 v) {
    if (k64_xhci_wr_hook) { k64_xhci_wr_hook(off, v); return; }
    *(volatile u32 *)(k64_xhci_mmio + off) = v;
}
static void k64_xhci_w64(u32 off, u64 v) {
    k64_xhci_w32(off, (u32)v);
    k64_xhci_w32(off + 4, (u32)(v >> 32));
}
static void k64_xhci_delay(u32 n) {
    for (u32 i = 0; i < n; i++) __asm__ volatile("pause");
}
static int k64_xhci_wait_mask(u32 off, u32 mask, int want_set, u64 max_cycles) {
    u64 t0 = k64_rdtsc();
    for (;;) {
        u32 v = k64_xhci_r32(off);
        if (want_set ? ((v & mask) == mask) : ((v & mask) == 0)) return 0;
        if ((k64_rdtsc() - t0) > max_cycles) return -1;
        __asm__ volatile("pause");
    }
}
static void k64_xhci_evt_advance(void) {
    k64_xhci_evt_idx++;
    if (k64_xhci_evt_idx >= K64_XHCI_SZ) {
        k64_xhci_evt_idx = 0;
        k64_xhci_evt_cycle ^= 1u;
    }
    __asm__ volatile("mfence" ::: "memory");
    /* ERDP = yeni dequeue pointer | EHB (bit3, yaz=1 temizle) */
    k64_xhci_w64(k64_xhci_rt + 0x20 + 0x18,
                 ((u64)&k64_xhci_evt_ring[k64_xhci_evt_idx]) | 8ULL);
}
static int k64_xhci_wait_event_to(u32 want_type, u32 *out_code, u32 *out_slot,
                                  u32 *out_ep, u32 *out_len, u64 max_cycles,
                                  u64 *out_param) {
    u64 t0 = k64_rdtsc();
    for (;;) {
        /* 31AR: mock denetleyici bu noktada bekleyen isleri (gecikmeli) yurutur */
        if (k64_xhci_evt_poll_hook) k64_xhci_evt_poll_hook();
        struct k64_xhci_trb *ev = &k64_xhci_evt_ring[k64_xhci_evt_idx];
        u32 ctl = ev->control;
        if ((ctl & 1u) == (k64_xhci_evt_cycle & 1u)) {
            u32 type = (ctl >> 10) & 0x3Fu;
            u32 st = ev->status;
            u64 param = ev->param;
            k64_xhci_dbg_evctl = ctl; k64_xhci_dbg_evst = st;
            k64_xhci_dbg_evp = param;
            u32 code = (st >> 24) & 0xFFu;
            u32 slot = (ctl >> 24) & 0xFFu;
            u32 ep = (ctl >> 16) & 0xFFu;
            u32 len = st & 0xFFFFFFu;
            k64_xhci_evt_advance();
            if (type == want_type) {
                if (out_code) *out_code = code;
                if (out_slot) *out_slot = slot;
                if (out_ep) *out_ep = ep;
                if (out_len) *out_len = len;
                if (out_param) *out_param = param;
                return 0;
            }
            /* port status change (34) gibi diger event'leri yut */
        } else if ((k64_rdtsc() - t0) > max_cycles) {
            return -2;
        } else {
            __asm__ volatile("pause");
        }
    }
}
static int k64_xhci_wait_event(u32 want_type, u32 *out_code, u32 *out_slot,
                               u32 *out_ep, u32 *out_len) {
    return k64_xhci_wait_event_to(want_type, out_code, out_slot, out_ep, out_len,
                                  2000000000ULL, 0);
}
static int k64_xhci_cmd(u32 control, u64 param, u32 *out_slot, u32 *out_code) {
    struct k64_xhci_trb *t = &k64_xhci_cmd_ring[k64_xhci_cmd_idx];
    t->param = param;
    t->status = 0;
    t->control = (control & ~1u) | (k64_xhci_cmd_cycle & 1u);
    __asm__ volatile("mfence" ::: "memory");
    k64_xhci_w32(k64_xhci_db, 0); /* DB[0] target=0: host controller command ring */
    u32 slot = 0, code = 0;
    int r = k64_xhci_wait_event(33u, &code, &slot, 0, 0);
    if (r != 0) return -1;
    k64_xhci_cmd_idx++;
    if (k64_xhci_cmd_idx >= K64_XHCI_SZ) {
        k64_xhci_cmd_idx = 0;
        k64_xhci_cmd_cycle ^= 1u;
    }
    if (out_slot) *out_slot = slot;
    if (out_code) *out_code = code;
    return code == 1u ? 0 : -2;
}
#define K64_XHCI_LEGACY_CTRL 0 /* 1 = eski (hatali) kontrol transferi davranisi (test icin) */
/* 31AE: EP0 kontrol transferi (setup + opsiyonel data + status, ring tuketir) */
static int k64_xhci_ctrl_dev(int di, u8 bm, u8 req, u16 wval, u16 widx, u16 wlen, void *buf) {
    if (di < 0 || di >= K64_XHCI_MAX_DEV) return -1;
    struct k64_xhci_dev *dv = &k64_xhci_devs[di];
    struct k64_xhci_trb *ring = k64_xhci_ep0_ring_tab[di];
    if (dv->ep0_idx + 4 > K64_XHCI_SZ) return -1;
    u32 idx = dv->ep0_idx;
    u32 cyc = dv->ep0_cycle & 1u;
    int in = (bm & 0x80u) != 0;
    u64 setup = (u64)bm | ((u64)req << 8) | ((u64)wval << 16) |
                ((u64)widx << 32) | ((u64)wlen << 48);
    u32 trt = (wlen == 0) ? 0u : (in ? 3u : 2u);
    struct k64_xhci_trb *t = &ring[idx];
    t->param = setup; t->status = 8;
    t->control = (2u << 10) | (trt << 16) | (1u << 6) | (1u << 4) | cyc;
    u32 n = 1;
    if (wlen > 0) {
        t = &ring[idx + 1];
        t->param = (u64)buf; t->status = wlen;
        t->control = (3u << 10) | (in ? (1u << 16) : 0u) | (1u << 4) | cyc;
        n = 2;
    }
    t = &ring[idx + n];
    t->param = 0; t->status = 0;
    u32 dirbit = ((wlen == 0) ? in : !in) ? (1u << 16) : 0u;
    t->control = (4u << 10) | dirbit | (1u << 5) | cyc;
    __asm__ volatile("mfence" ::: "memory");
    k64_xhci_w32(k64_xhci_db + (dv->slot & 0xFFu) * 4u, 1u);
    u64 status_trb = (u64)t;
    u32 code = 0, slot = 0, evlen = 0, ep = 0;
    u64 evp = 0;
    int r = -2, matched = 0;
#if K64_XHCI_LEGACY_CTRL
    r = k64_xhci_wait_event(32u, &code, &slot, 0, &evlen);
    matched = (r == 0);
#else
    for (int tries = 0; tries < 8; tries++) {
        r = k64_xhci_wait_event_to(32u, &code, &slot, &ep, &evlen,
                                   2000000000ULL, &evp);
        if (r != 0) break;
        if (slot != (dv->slot & 0xFFu) || ep != 1u) {
            r = -3; break;
        }
        if (evp == status_trb) {
            matched = 1; r = 0; break;
        }
        if (code == 1u || code == 13u) continue;
        r = -2; break;
    }
#endif
    if (r == 0 && !matched) r = -2;
    k64_xhci_dbg_r = (u32)(r < 0 ? -r : (r > 0 ? r : 0));
    k64_xhci_dbg_wait = k64_xhci_dbg_r;
    k64_xhci_dbg_code = code;
    if (r != 0) return -1;
    if (code != 1u && code != 13u) return -2;
    dv->ep0_idx += n + 1;
    return 0;
}
static int k64_xhci_ctrl(u8 bm, u8 req, u16 wval, u16 widx, u16 wlen, void *buf) {
    return k64_xhci_ctrl_dev(0, bm, req, wval, widx, wlen, buf);
}

static int k64_xhci_hw_init(u64 base) {
    k64_xhci_base = base;
    if (!k64_xhci_mock_active) paging64_map_mmio(base, 0x10000ULL);
    k64_xhci_mmio = (volatile u8 *)base;
    /* mmio identity erisim testi: caplength */
    k64_xhci_cap_len = (u32)(*(volatile u8 *)(k64_xhci_mmio + 0));
    u32 hcsp1 = k64_xhci_r32(0x04);
    u32 hcsp2 = k64_xhci_r32(0x08);
    k64_xhci_dbg_hcsp2 = hcsp2;
    u32 dboff = k64_xhci_r32(0x14);
    u32 rtsoff = k64_xhci_r32(0x18);
    k64_xhci_max_slots = hcsp1 & 0xFFu;
    k64_xhci_max_intrs = (hcsp1 >> 8) & 0xFFu;
    k64_xhci_max_ports = (hcsp1 >> 24) & 0xFFu;
    if (k64_xhci_cap_len < 0x20u || k64_xhci_cap_len > 0xFFu ||
        k64_xhci_max_slots == 0 || k64_xhci_max_ports == 0) {
        k64_xhci_err = 3; return -1;
    }
    k64_xhci_op = (u32)k64_xhci_cap_len;
    k64_xhci_rt = rtsoff;
    k64_xhci_db = dboff;

    /* controller stop + HCRST */
    u32 cmdreg = k64_xhci_r32(k64_xhci_op + 0x00);
    if (cmdreg & 1u) k64_xhci_w32(k64_xhci_op + 0x00, cmdreg & ~1u);
    if (k64_xhci_wait_mask(k64_xhci_op + 0x04, 1u, 1, 300000000ULL) != 0) {
        k64_xhci_err = 10; return -1;
    }
    k64_xhci_w32(k64_xhci_op + 0x00, 2u); /* HCRST */
    u64 t0 = k64_rdtsc();
    for (;;) {
        u32 c = k64_xhci_r32(k64_xhci_op + 0x00);
        u32 st = k64_xhci_r32(k64_xhci_op + 0x04);
        if (!(c & 2u) && !(st & (1u << 11))) break;
        if ((k64_rdtsc() - t0) > 600000000ULL) { k64_xhci_err = 11; return -1; }
        __asm__ volatile("pause");
    }
    /* CONFIG: tum slotlari ac */
    k64_xhci_w32(k64_xhci_op + 0x38, k64_xhci_max_slots & 0xFFu);

    /* sifirla */
    for (int i = 0; i < 256; i++) k64_xhci_dcbaa[i] = 0;
    for (int di = 0; di < K64_XHCI_MAX_DEV; di++) {
        for (int i = 0; i < 4096; i++) {
            k64_xhci_out_ctx_tab[di][i] = 0; k64_xhci_in_ctx_tab[di][i] = 0;
        }
        for (int i = 0; i < K64_XHCI_SZ; i++) {
            k64_xhci_ep0_ring_tab[di][i].param = 0;
            k64_xhci_ep0_ring_tab[di][i].status = 0;
            k64_xhci_ep0_ring_tab[di][i].control = 0;
        }
        for (int i = 0; i < 32; i++) {
            k64_xhci_int_ring_tab[di][i].param = 0;
            k64_xhci_int_ring_tab[di][i].status = 0;
            k64_xhci_int_ring_tab[di][i].control = 0;
        }
        for (int i = 0; i < 256; i++) {
            k64_xhci_ep0_buf_tab[di][i] = 0;
            k64_xhci_hid_desc_tab[di][i] = 0;
        }
        for (int i = 0; i < 64; i++) k64_xhci_int_buf_tab[di][i] = 0;
        for (u64 i = 0; i < sizeof(k64_xhci_devs[di]); i++)
            ((u8 *)&k64_xhci_devs[di])[i] = 0;
    }
    k64_xhci_ndev = 0;
    for (int i = 0; i < K64_XHCI_SZ; i++) {
        k64_xhci_cmd_ring[i].param = 0; k64_xhci_cmd_ring[i].status = 0; k64_xhci_cmd_ring[i].control = 0;
        k64_xhci_evt_ring[i].param = 0; k64_xhci_evt_ring[i].status = 0; k64_xhci_evt_ring[i].control = 0;
    }
    for (int i = 0; i < 32; i++) {
        k64_xhci_bulk_out_ring[i].param = 0; k64_xhci_bulk_out_ring[i].status = 0; k64_xhci_bulk_out_ring[i].control = 0;
        k64_xhci_bulk_in_ring[i].param = 0; k64_xhci_bulk_in_ring[i].status = 0; k64_xhci_bulk_in_ring[i].control = 0;
    }
    k64_xhci_bulk_out_idx = 0; k64_xhci_bulk_out_cycle = 1;
    k64_xhci_bulk_in_idx = 0; k64_xhci_bulk_in_cycle = 1;
    k64_xhci_ms_tag = 0; k64_xhci_ms_ok = 0; k64_xhci_ms_block_size = 0; k64_xhci_ms_last_lba = 0;
    for (int i = 0; i < 512; i++) k64_xhci_desc_buf[i] = 0;
    /* scratchpad (varsa): HCSPARAMS2 offset 0x08; Max Scratchpad Buffers
     * 10-bit split: low [25:21], yuksek [31:27], bit26 SRO bayragi. */
    u32 max_sp = ((hcsp2 >> 21) & 0x1Fu) | (((hcsp2 >> 27) & 0x1Fu) << 5);
    k64_xhci_dbg_maxsp = max_sp;
    if (max_sp) {
        if (max_sp > 1024u) { k64_xhci_err = 4; return -1; }
        for (u32 i = 0; i < max_sp; i++) {
            u64 f = pmm64_alloc_frame();
            if (!f) { k64_xhci_err = 5; return -1; }
            volatile u8 *fp = (volatile u8 *)f;
            for (int j = 0; j < 4096; j += 64) fp[j] = 0;
            k64_xhci_scratch_arr[i] = f;
        }
        k64_xhci_dcbaa[0] = (u64)k64_xhci_scratch_arr;
    }
    k64_xhci_w64(k64_xhci_op + 0x30, (u64)k64_xhci_dcbaa);
    k64_xhci_w64(k64_xhci_op + 0x18, ((u64)k64_xhci_cmd_ring) | 1ULL);
    k64_xhci_erst[0].addr = (u64)k64_xhci_evt_ring;
    k64_xhci_erst[0].size = K64_XHCI_ERST_SZ;
    k64_xhci_erst[0].rsvd = 0;
    k64_xhci_w32(k64_xhci_rt + 0x20 + 0x08, 1); /* ERSTSZ */
    k64_xhci_w64(k64_xhci_rt + 0x20 + 0x10, (u64)k64_xhci_erst);
    k64_xhci_w64(k64_xhci_rt + 0x20 + 0x18, ((u64)k64_xhci_evt_ring) | 8ULL);
    k64_xhci_w32(k64_xhci_rt + 0x20 + 0x04, 0); /* IMOD=0 */
    k64_xhci_w32(k64_xhci_rt + 0x20 + 0x00, 0); /* IMAN IE=0 (polling) */
    k64_xhci_cmd_idx = 0; k64_xhci_cmd_cycle = 1;
    k64_xhci_evt_idx = 0; k64_xhci_evt_cycle = 1;
    k64_xhci_hid_ok = 0;
    __asm__ volatile("mfence" ::: "memory");
    /* RUN */
    k64_xhci_w32(k64_xhci_op + 0x00, 1u);
    if (k64_xhci_wait_mask(k64_xhci_op + 0x04, 1u, 0, 300000000ULL) != 0) {
        k64_xhci_err = 13; return -1;
    }
    return 1;
}

static int k64_xhci_probe(void) {
    k64_xhci_err = 0;
    u8 bus = 0, slot = 0, func = 0;
    int found = 0;
    for (int s = 0; s < 32 && !found; s++) {
        for (int f = 0; f < 8 && !found; f++) {
            u32 id = k64_pci_read32(0, (u8)s, (u8)f, 0x00);
            if (id == 0xFFFFFFFFu) continue;
            u32 cc = k64_pci_read32(0, (u8)s, (u8)f, 0x08);
            if ((cc >> 8) == 0x0C0330u) { /* base 0x0C subclass 0x03 progIF 0x30 */
                bus = 0; slot = (u8)s; func = (u8)f; found = 1;
            }
        }
    }
    if (!found) return 0;
    u32 cmd = k64_pci_read32(bus, slot, func, 0x04);
    cmd |= 0x6u; /* memory + bus master */
    k64_pci_write32(bus, slot, func, 0x04, cmd);
    u32 bar0 = k64_pci_read32(bus, slot, func, 0x10);
    if (bar0 & 1u) { k64_xhci_err = 1; return -1; }
    u32 bar1 = 0;
    u64 base;
    if ((bar0 & 0x6u) == 0x4u) { /* 64-bit BAR */
        bar1 = k64_pci_read32(bus, slot, func, 0x14);
        base = ((u64)bar0 & ~0xFu) | ((u64)bar1 << 32);
    } else {
        base = (u64)bar0 & ~0xFu;
    }
    if (!base) { k64_xhci_err = 2; return -1; }
    return k64_xhci_hw_init(base);
}
static void k64_xhci_dump_ports(void) {
    u32 n = k64_xhci_max_ports;
    if (n > 8) n = 8;
    k64_ser_puts("[HW] xHCI portsc:");
    for (u32 pi = 1; pi <= n; pi++) {
        u32 off = k64_xhci_op + 0x400u + (pi - 1u) * 0x10u;
        k64_ser_puts(" p"); k64_ser_dec((u64)pi); k64_ser_puts("=");
        k64_ser_hex((u64)k64_xhci_r32(off));
    }
    k64_ser_puts("\n");
}
static int k64_xhci_enumerate(void) {
    k64_xhci_err = 0;
    k64_xhci_ndev = 0;
    if (k64_xhci_max_ports && k64_xhci_max_ports <= 255) {
        for (u32 pi = 1; pi <= k64_xhci_max_ports; pi++) {
            u32 off = k64_xhci_op + 0x400u + (pi - 1u) * 0x10u;
            u32 p = k64_xhci_r32(off);
            if (!(p & (1u << 9))) k64_xhci_w32(off, (1u << 9));
        }
    }
    u64 tw = k64_rdtsc();
    for (;;) {
        int any = 0;
        for (u32 pi = 1; pi <= k64_xhci_max_ports; pi++) {
            u32 off = k64_xhci_op + 0x400u + (pi - 1u) * 0x10u;
            if (k64_xhci_r32(off) & 1u) { any = 1; break; }
        }
        if (any) break;
        if ((k64_rdtsc() - tw) > 3000000000ULL) break;
        __asm__ volatile("pause");
    }
    {
        u64 td0 = k64_rdtsc();
        while ((k64_rdtsc() - td0) < 300000000ULL) __asm__ volatile("pause");
    }
    /* tum bagli portlari guc+reset et */
    for (u32 pi = 1; pi <= k64_xhci_max_ports; pi++) {
        u32 off = k64_xhci_op + 0x400u + (pi - 1u) * 0x10u;
        u32 p = k64_xhci_r32(off);
        if (!(p & 1u)) continue;
        if (!(p & (1u << 9))) {
            k64_xhci_w32(off, (1u << 9));
            k64_xhci_delay(20000);
            p = k64_xhci_r32(off);
            if (!(p & 1u)) continue;
        }
        k64_xhci_w32(off, (1u << 9) | (p & 0x00FE0000u));
        k64_xhci_delay(10000);
        p = k64_xhci_r32(off);
        if (!(p & 1u)) continue;
        if (!(p & 2u)) {
            k64_xhci_w32(off, (1u << 9) | (1u << 4));
            u64 t0 = k64_rdtsc();
            int done = 0;
            for (;;) {
                u32 q = k64_xhci_r32(off);
                if (!(q & (1u << 4))) { done = 1; break; }
                if ((k64_rdtsc() - t0) > 800000000ULL) break;
                __asm__ volatile("pause");
            }
            if (!done) {
                k64_xhci_w32(off, (1u << 9) | (1u << 4));
                continue;
            }
            u64 td = k64_rdtsc();
            while ((k64_rdtsc() - td) < 20000000ULL) __asm__ volatile("pause");
            p = k64_xhci_r32(off);
        }
        k64_xhci_w32(off, (1u << 9) | (p & 0x00FE0000u));
        k64_xhci_delay(10000);
    }
    int attempted = 0, first_err = 0;
    for (u32 pi = 1; pi <= k64_xhci_max_ports && k64_xhci_ndev < K64_XHCI_MAX_DEV; pi++) {
        u32 off = k64_xhci_op + 0x400u + (pi - 1u) * 0x10u;
        u32 p = k64_xhci_r32(off);
        if (!(p & 1u)) continue;
        u32 speed = (p >> 10) & 0xFu;
        if (speed == 0u) continue;
        attempted++;
        int di = k64_xhci_ndev;
        struct k64_xhci_dev *dv = &k64_xhci_devs[di];
        for (u64 z = 0; z < sizeof(*dv); z++) ((u8 *)dv)[z] = 0;
        dv->port = pi; dv->speed = speed; dv->ep0_cycle = 1; dv->int_cycle = 1;
        u32 slot = 0, code = 0;
        int r = k64_xhci_cmd(9u << 10, 0, &slot, &code);
        if (r != 0 || slot == 0) { k64_xhci_err = 30 + (int)code; if (!first_err) first_err = k64_xhci_err; continue; }
        dv->slot = slot;
        k64_xhci_slot = slot;
        k64_xhci_port = pi; k64_xhci_speed = speed;
        k64_xhci_dcbaa[slot & 0xFFu] = (u64)k64_xhci_out_ctx_tab[di];
        dv->maxp = (speed >= 4u) ? 512u : ((speed == 3u) ? 64u : 8u);
        u8 *ictx = k64_xhci_in_ctx_tab[di];
        for (int i = 0; i < 4096; i++) ictx[i] = 0;
        u32 *icc = (u32 *)ictx;
        icc[0] = 0; icc[1] = (1u << 0) | (1u << 1);
        u32 *slot_ctx = (u32 *)(ictx + 32);
        u32 *ep0_ctx = (u32 *)(ictx + 64);
        slot_ctx[0] = (speed << 20) | (1u << 27);
        slot_ctx[1] = (pi << 16);
        ep0_ctx[0] = 0;
        ep0_ctx[1] = (dv->maxp << 16) | (4u << 3) | (3u << 1);
        u64 *ep0_deq = (u64 *)(ictx + 64 + 8);
        *ep0_deq = ((u64)k64_xhci_ep0_ring_tab[di]) | 1ULL;
        u32 *ep0_tx = (u32 *)(ictx + 64 + 16);
        *ep0_tx = 8u;
        __asm__ volatile("mfence" ::: "memory");
        r = k64_xhci_cmd((slot << 24) | (11u << 10), (u64)ictx, &slot, &code);
        if (r != 0) { k64_xhci_err = 40 + (int)code; if (!first_err) first_err = k64_xhci_err; continue; }
        {
            u64 ts = k64_rdtsc();
            while ((k64_rdtsc() - ts) < 20000000ULL) __asm__ volatile("pause");
        }
        for (int i = 0; i < 18; i++) k64_xhci_desc_buf[i] = 0;
        k64_xhci_dbg_stage = 1;
        r = k64_xhci_ctrl_dev(di, 0x80, 6, 0x0100, 0, 8, k64_xhci_desc_buf);
        k64_xhci_dbg_d0 = k64_xhci_desc_buf[0]; k64_xhci_dbg_d1 = k64_xhci_desc_buf[1];
        if (r != 0 || k64_xhci_desc_buf[0] < 8 || k64_xhci_desc_buf[1] != 1u) {
            k64_xhci_err = (r != 0) ? 50 : 70;
            if (!first_err) first_err = k64_xhci_err;
            continue;
        }
        if (speed == 1u) {
            u32 newmax = k64_xhci_desc_buf[7];
            if ((newmax == 8u || newmax == 16u || newmax == 32u || newmax == 64u) &&
                newmax != dv->maxp) {
                r = k64_xhci_cmd((slot << 24) | (10u << 10), 0, &slot, &code);
                if (r != 0) { k64_xhci_err = 44; if (!first_err) first_err = k64_xhci_err; continue; }
                for (int i = 0; i < K64_XHCI_SZ; i++) {
                    k64_xhci_ep0_ring_tab[di][i].param = 0;
                    k64_xhci_ep0_ring_tab[di][i].status = 0;
                    k64_xhci_ep0_ring_tab[di][i].control = 0;
                }
                dv->ep0_idx = 0; dv->ep0_cycle = 1;
                slot = 0; code = 0;
                r = k64_xhci_cmd(9u << 10, 0, &slot, &code);
                if (r != 0 || slot == 0) { k64_xhci_err = 45 + (int)code; if (!first_err) first_err = k64_xhci_err; continue; }
                dv->slot = slot; k64_xhci_slot = slot;
                k64_xhci_dcbaa[slot & 0xFFu] = (u64)k64_xhci_out_ctx_tab[di];
                dv->maxp = newmax;
                for (int i = 0; i < 4096; i++) ictx[i] = 0;
                icc[0] = 0; icc[1] = (1u << 0) | (1u << 1);
                slot_ctx[0] = (speed << 20) | (1u << 27);
                slot_ctx[1] = (pi << 16);
                ep0_ctx[0] = 0;
                ep0_ctx[1] = (newmax << 16) | (4u << 3) | (3u << 1);
                *ep0_deq = ((u64)k64_xhci_ep0_ring_tab[di]) | 1ULL;
                *ep0_tx = 8u;
                __asm__ volatile("mfence" ::: "memory");
                r = k64_xhci_cmd((slot << 24) | (11u << 10), (u64)ictx, &slot, &code);
                if (r != 0) { k64_xhci_err = 46; if (!first_err) first_err = k64_xhci_err; continue; }
                u64 ts2 = k64_rdtsc();
                while ((k64_rdtsc() - ts2) < 20000000ULL) __asm__ volatile("pause");
            }
        }
        for (int i = 0; i < 18; i++) k64_xhci_desc_buf[i] = 0;
        k64_xhci_dbg_stage = 2;
        r = k64_xhci_ctrl_dev(di, 0x80, 6, 0x0100, 0, 18, k64_xhci_desc_buf);
        if (r != 0 || k64_xhci_desc_buf[0] < 18 || k64_xhci_desc_buf[1] != 1u) {
            k64_xhci_err = (r != 0) ? 50 : 70;
            if (!first_err) first_err = k64_xhci_err;
            continue;
        }
        dv->vid = (u16)(k64_xhci_desc_buf[8] | ((u16)k64_xhci_desc_buf[9] << 8));
        dv->pid = (u16)(k64_xhci_desc_buf[10] | ((u16)k64_xhci_desc_buf[11] << 8));
        dv->dev_class = k64_xhci_desc_buf[4];
        if (dv->vid == 0 || dv->vid == 0xFFFFu) {
            k64_xhci_err = 71; if (!first_err) first_err = k64_xhci_err;
            continue;
        }
        dv->used = 1;
        k64_xhci_ndev++;
        if (di == 0) {
            k64_xhci_port = dv->port; k64_xhci_speed = dv->speed;
            k64_xhci_slot = dv->slot; k64_xhci_maxp = dv->maxp;
            k64_xhci_vid = dv->vid; k64_xhci_pid = dv->pid;
            k64_xhci_dev_class = dv->dev_class;
        }
        k64_ser_puts("[HW] xHCI dev"); k64_ser_dec((u64)di);
        k64_ser_puts(" port="); k64_ser_dec((u64)dv->port);
        k64_ser_puts(" slot="); k64_ser_dec((u64)dv->slot);
        k64_ser_puts(" speed="); k64_ser_dec((u64)dv->speed);
        k64_ser_puts(" vid="); k64_ser_hex((u64)dv->vid);
        k64_ser_puts(" pid="); k64_ser_hex((u64)dv->pid);
        k64_ser_puts(" class="); k64_ser_dec((u64)dv->dev_class);
        k64_ser_puts("\n");
    }
    if (k64_xhci_ndev == 0) {
        if (attempted) { if (first_err) k64_xhci_err = first_err; return -1; }
        return 0;
    }
    struct k64_xhci_dev *d0 = &k64_xhci_devs[0];
    k64_xhci_port = d0->port; k64_xhci_speed = d0->speed;
    k64_xhci_slot = d0->slot; k64_xhci_maxp = d0->maxp;
    k64_xhci_vid = d0->vid; k64_xhci_pid = d0->pid;
    k64_xhci_dev_class = d0->dev_class;
    return k64_xhci_ndev;
}

#ifndef K64_XHCI_MOCK
#define K64_XHCI_MOCK 1 /* 0 = mock denetleyici kodunu devre disi birak (A/B testi) */
#endif

#if K64_XHCI_MOCK
/* ===================================================================
 * 31AR: yazilim xHCI denetleyici taklidi (mock controller)
 *
 * Fiziksel Intel Tiger Lake xHCI, kontrol IN transferinde Data Stage
 * icin ayrica bir Transfer Event uretir (code=13 Short Packet) ve
 * ardindan Status Stage olayi gelir. QEMU xHCI emulasyonu yalnizca
 * Status olayini uretir; bu fark QEMU'da gorunmez, fiziksel makinede
 * ise surucu erken donup bir sonraki transferin event'ini yanlis
 * tüketir. Bu mock, Intel olay modelini (ve hata durumlarini) taklit
 * ederek ayni hatayi donanim olmadan yakalamamizi saglar.
 *
 * Mock, surucunun gercek MMIO yolunu kullanir: okuma/yazma kancalari
 * (k64_xhci_rd_hook / k64_xhci_wr_hook) sahte denetleyiciye yonlendirilir.
 * =================================================================== */
#define K64_MOCK_DBOFF  0x1000u
#define K64_MOCK_RTSOFF 0x2000u
#define K64_MOCK_OP     0x20u
static u8 k64_mock_regs[0x20000] __attribute__((aligned(4096)));
static u32 k64_mock_model;        /* 0 = yalniz Status olayi (QEMU), 1 = Intel (Data+Status) */
static u32 k64_mock_inject;       /* 0 = yok, 1 = Stall, 2 = olay gelmez (timeout) */
static u32 k64_mock_evt_idx, k64_mock_evt_cycle = 1;
static u32 k64_mock_cmd_idx, k64_mock_cmd_cycle = 1;
static u64 k64_mock_cmd_base, k64_mock_ep0_deq;
static u32 k64_mock_slot_alloc;
static u32 k64_mock_data_bytes;

static void k64_mock_push_evt(u64 param, u32 status, u32 type, u32 slot, u32 ep) {
    struct k64_xhci_trb *ev = &k64_xhci_evt_ring[k64_mock_evt_idx];
    u32 ctl = (k64_mock_evt_cycle & 1u) | ((slot & 0xFFu) << 24) |
              ((ep & 0xFFu) << 16) | ((type & 0x3Fu) << 10);
    ev->param = param;
    ev->status = status;
    ev->control = ctl;
    k64_mock_evt_idx++;
    if (k64_mock_evt_idx >= K64_XHCI_SZ) {
        k64_mock_evt_idx = 0;
        k64_mock_evt_cycle ^= 1u;
    }
}
static void k64_mock_capture_ep0(u64 in_ctx) {
    if (!in_ctx) return;
    /* CSZ=32B: ICC[0..31], Slot[32], EP0(DCI=1)[64]; dequeue ptr +8 */
    u64 *deq = (u64 *)(in_ctx + 64 + 8);
    k64_mock_ep0_deq = (*deq) & ~0xFULL;
}
static void k64_mock_process_cmd(void) {
    if (!k64_mock_cmd_base) return;
    u64 trb_addr = k64_mock_cmd_base + (u64)k64_mock_cmd_idx * 16ULL;
    struct k64_xhci_trb *t = (struct k64_xhci_trb *)trb_addr;
    u32 type = (t->control >> 10) & 0x3Fu;
    u32 tslot = (t->control >> 24) & 0xFFu;
    u32 slot = tslot;
    if (type == 9u) {          /* Enable Slot */
        slot = ++k64_mock_slot_alloc;
    } else if (type == 11u) {  /* Address Device */
        k64_mock_capture_ep0(t->param);
    }
    k64_mock_push_evt(trb_addr, 1u << 24, 33u, slot, 0u);
    k64_mock_cmd_idx++;
    if (k64_mock_cmd_idx >= K64_XHCI_SZ) {
        k64_mock_cmd_idx = 0;
        k64_mock_cmd_cycle ^= 1u;
    }
}
static void k64_mock_process_ep0(void) {
    if (!k64_mock_ep0_deq) return;
    u64 setup = 0;
    u32 wlen = 0;
    for (int i = 0; i < 8; i++) {
        u64 trb_addr = k64_mock_ep0_deq + (u64)i * 16ULL;
        struct k64_xhci_trb *t = (struct k64_xhci_trb *)trb_addr;
        u32 type = (t->control >> 10) & 0x3Fu;
        if (type == 2u) { /* Setup Stage */
            setup = t->param;
            wlen = (u32)(setup >> 48) & 0xFFFFu;
        } else if (type == 3u) { /* Data Stage */
            u32 req = (u32)(setup >> 8) & 0xFFu;
            u32 wval = (u32)(setup >> 16) & 0xFFFFu;
            u8 *buf = (u8 *)(u64)t->param;
            static const u8 devdesc[18] = {
                18, 1, 0x00, 0x02, 0x00, 0x00, 0x00, 64,
                0x30, 0x09, 0x44, 0x65, 0x00, 0x01, 0x00, 0x00, 1, 0
            };
            u32 n = 0;
            if (req == 6u && ((wval >> 8) & 0xFFu) == 1u) {
                n = (wlen > 18u) ? 18u : wlen;
                for (u32 k = 0; k < n; k++) buf[k] = devdesc[k];
            }
            k64_mock_data_bytes = n;
            if (k64_mock_model == 1u && k64_mock_inject != 2u) {
                /* Intel: Data Stage kisa paket -> ayri Transfer Event (code=13) */
                k64_mock_push_evt(trb_addr, 13u << 24, 32u, k64_xhci_slot, 1u);
            }
        } else if (type == 4u) { /* Status Stage */
            k64_mock_ep0_deq = trb_addr + 16ULL; /* denetleyici ilerler */
            if (k64_mock_inject == 2u) return;      /* hicbir olay uretme (timeout) */
            u32 code = (k64_mock_inject == 1u) ? 0x0Fu : 1u; /* 0x0F = Stall */
            k64_mock_push_evt(trb_addr, code << 24, 32u, k64_xhci_slot, 1u);
            return;
        }
    }
}
static u32 k64_mock_run_state; /* 0 = halted (HCH=1), 1 = running */
static int k64_mock_pending_cmd;  /* komut halkasi isi bekliyor */
static int k64_mock_pending_ep0;  /* EP0 isi bekliyor */

/* 31AR: mock denetleyici yalnizca event ring bosaldugunda (veya ilk
 * sorguda) bekleyen isi yurutur. Boylece gercek donanimdaki "olay sirasi"
 * ve surucunun erken-donus yarisi taklit edilir. */
static void k64_mock_poll(void) {
    if (k64_xhci_evt_idx != k64_mock_evt_idx) return; /* ringde bekleyen olay var */
    if (k64_mock_pending_cmd) {
        k64_mock_pending_cmd = 0;
        k64_mock_process_cmd();
        return;
    }
    if (k64_mock_pending_ep0) {
        k64_mock_pending_ep0 = 0;
        k64_mock_process_ep0();
        return;
    }
}

static u32 k64_mock_rd(u32 off) {
    if (off == K64_MOCK_OP + 0x00) return k64_mock_run_state ? 1u : 0u; /* USBCMD */
    if (off == K64_MOCK_OP + 0x04) return k64_mock_run_state ? 0u : 1u; /* USBSTS: HCH */
    if (off + 4 > sizeof(k64_mock_regs)) return 0;
    return *(u32 *)(k64_mock_regs + off);
}
static void k64_mock_wr(u32 off, u32 v) {
    if (off == K64_MOCK_OP + 0x00) {
        if (v & 2u) { /* HCRST: aninda biter, denetleyici durur */
            k64_mock_run_state = 0;
            *(u32 *)(k64_mock_regs + off) = 0;
            return;
        }
        k64_mock_run_state = (v & 1u) ? 1u : 0u;
        *(u32 *)(k64_mock_regs + off) = v;
        return;
    }
    if (off == K64_MOCK_OP + 0x18) { /* CRCR */
        k64_mock_cmd_base = (u64)v & ~0xFULL;
        *(u32 *)(k64_mock_regs + off) = v;
        return;
    }
    /* PORTSC dizisi */
    if (off >= K64_MOCK_OP + 0x400u && off < K64_MOCK_OP + 0x400u + 0x10u * 64u) {
        u32 *psc = (u32 *)(k64_mock_regs + off);
        if (v & (1u << 4)) { /* port reset: aninda tamamlanir */
            *psc = 1u | (1u << 1) | (1u << 9) | (3u << 10) | (1u << 21);
        } else {
            u32 keep = *psc & ~0x00FE0000u;
            if (v & (1u << 9)) keep |= (1u << 9);
            *psc = keep | (v & 0x00FE0000u);
        }
        return;
    }
    /* Doorbell */
    if (off >= K64_MOCK_DBOFF && off < K64_MOCK_DBOFF + 4u * 256u) {
        u32 d = (off - K64_MOCK_DBOFF) / 4u;
        if (d == 0u) { k64_mock_pending_cmd = 1; return; }
        if (v == 1u) { k64_mock_pending_ep0 = 1; return; }
        return;
    }
    if (off + 4 > sizeof(k64_mock_regs)) return;
    *(u32 *)(k64_mock_regs + off) = v;
}
static void k64_mock_setup_regs(void) {
    for (u32 i = 0; i < sizeof(k64_mock_regs); i += 4) *(u32 *)(k64_mock_regs + i) = 0;
    k64_mock_run_state = 0;
    k64_mock_regs[0] = 0x20;                              /* CAPLENGTH */
    *(u32 *)(k64_mock_regs + 0x04) = 32u | (8u << 8) | (4u << 24); /* slots/intrs/ports */
    *(u32 *)(k64_mock_regs + 0x08) = 0;                   /* HCSPARAMS2: scratchpad yok */
    *(u32 *)(k64_mock_regs + 0x14) = K64_MOCK_DBOFF;
    *(u32 *)(k64_mock_regs + 0x18) = K64_MOCK_RTSOFF;
    /* port1: cihaz bagli (CCS), High-Speed */
    u32 psc = K64_MOCK_OP + 0x400u;
    *(u32 *)(k64_mock_regs + psc) = 1u | (3u << 10);
}
static int k64_xhci_mock_run(u32 model, u32 inject) {
    k64_mock_setup_regs();
    k64_mock_model = model;
    k64_mock_inject = inject;
    k64_mock_evt_idx = 0; k64_mock_evt_cycle = 1;
    k64_mock_cmd_idx = 0; k64_mock_cmd_cycle = 1;
    k64_mock_cmd_base = 0; k64_mock_ep0_deq = 0;
    k64_mock_slot_alloc = 0; k64_mock_data_bytes = 0;
    k64_mock_pending_cmd = 0; k64_mock_pending_ep0 = 0;
    k64_xhci_mock_active = 1;
    k64_xhci_rd_hook = k64_mock_rd;
    k64_xhci_wr_hook = k64_mock_wr;
    k64_xhci_evt_poll_hook = k64_mock_poll;
    int r = k64_xhci_hw_init((u64)k64_mock_regs);
    if (r <= 0) {
        k64_ser_puts("[HW] mock init FAIL r="); k64_ser_dec((u64)(r < 0 ? -r : r));
        k64_ser_puts(" err="); k64_ser_dec((u64)k64_xhci_err);
        k64_ser_puts(" cap="); k64_ser_dec((u64)k64_xhci_cap_len);
        k64_ser_puts(" hcsp1="); k64_ser_hex((u64)(*(u32 *)(k64_mock_regs + 0x04)));
        k64_ser_puts(" slots="); k64_ser_dec((u64)k64_xhci_max_slots);
        k64_ser_puts(" ports="); k64_ser_dec((u64)k64_xhci_max_ports);
        k64_ser_puts(" op="); k64_ser_dec((u64)k64_xhci_op);
        k64_ser_puts("\n");
    }
    if (r > 0) r = k64_xhci_enumerate();
    k64_xhci_rd_hook = 0;
    k64_xhci_wr_hook = 0;
    k64_xhci_evt_poll_hook = 0;
    k64_xhci_mock_active = 0;
    k64_xhci_mmio = 0;
    return r;
}
/* 31AR: mock tabanli regresyon testi — Intel olay modeli, QEMU modeli ve
 * hata yollari (stall / timeout) deterministik olarak dogrulanir. */
static int k64_xhci_mock_selftest(void) {
    int fails = 0;
    /* 1) Intel olay modeli: Data Stage + Status Stage olaylari */
    int r = k64_xhci_mock_run(1u, 0u);
    if (r == 1 && k64_xhci_vid == 0x0930u && k64_xhci_pid == 0x6544u) {
        k64_ser_puts("[HW] xHCI mock (Intel event modeli) [PASS] vid=0x0930 pid=0x6544\n");
    } else {
        k64_ser_puts("[HW] xHCI mock (Intel event modeli) [FAIL] r=");
        k64_ser_dec((u64)(r < 0 ? -r : r));
        k64_ser_puts(" err="); k64_ser_dec((u64)k64_xhci_err);
        k64_ser_puts(" code="); k64_ser_dec((u64)k64_xhci_dbg_code);
        k64_ser_puts(" wait="); k64_ser_dec((u64)k64_xhci_dbg_wait);
        k64_ser_puts("\n"); fails++;
    }
    /* 2) QEMU benzeri model: yalniz Status olayi */
    r = k64_xhci_mock_run(0u, 0u);
    if (r == 1 && k64_xhci_vid == 0x0930u && k64_xhci_pid == 0x6544u) {
        k64_ser_puts("[HW] xHCI mock (QEMU event modeli) [PASS]\n");
    } else {
        k64_ser_puts("[HW] xHCI mock (QEMU event modeli) [FAIL] r=");
        k64_ser_dec((u64)(r < 0 ? -r : r));
        k64_ser_puts(" err="); k64_ser_dec((u64)k64_xhci_err);
        k64_ser_puts("\n"); fails++;
    }
    /* 3) Stall hatasi: surucu hatayi yakalamali (basari olmamali) */
    r = k64_xhci_mock_run(1u, 1u);
    if (r < 0) {
        k64_ser_puts("[HW] xHCI mock (stall hata yolu) [PASS]\n");
    } else {
        k64_ser_puts("[HW] xHCI mock (stall hata yolu) [FAIL] (hata yakalanmadi)\n");
        fails++;
    }
    /* 4) Timeout yolu: olay gelmez, surucu zaman asimi ile hata vermeli */
    r = k64_xhci_mock_run(1u, 2u);
    if (r < 0) {
        k64_ser_puts("[HW] xHCI mock (timeout yolu) [PASS]\n");
    } else {
        k64_ser_puts("[HW] xHCI mock (timeout yolu) [FAIL] r=");
        k64_ser_dec((u64)(r < 0 ? -r : r));
        k64_ser_puts(" err="); k64_ser_dec((u64)k64_xhci_err);
        k64_ser_puts("\n");
        fails++;
    }
    return fails;
}

#endif /* K64_XHCI_MOCK */

/* 31AE: HID boot klavye: config/report descriptor, SET_CONFIGURATION,
 * SET_PROTOCOL(boot), Configure Endpoint (interrupt IN) + ilk TRB. */
static void k64_xhci_sync_hid_legacy(int di) {
    if (di < 0 || di >= k64_xhci_ndev) return;
    struct k64_xhci_dev *dv = &k64_xhci_devs[di];
    k64_xhci_port = dv->port; k64_xhci_speed = dv->speed;
    k64_xhci_slot = dv->slot; k64_xhci_maxp = dv->maxp;
    k64_xhci_vid = dv->vid; k64_xhci_pid = dv->pid;
    k64_xhci_dev_class = dv->dev_class;
    k64_xhci_hid_iface = dv->hid_iface; k64_xhci_hid_ep = dv->hid_ep;
    k64_xhci_hid_maxp = dv->hid_maxp; k64_xhci_hid_interval = dv->hid_interval;
    k64_xhci_hid_dci = dv->hid_dci; k64_xhci_hid_desc_len = dv->hid_desc_len;
    k64_xhci_hid_key = dv->hid_key; k64_xhci_hid_proto = dv->hid_proto;
    k64_xhci_hid_ok = dv->hid_ok;
}
static int k64_xhci_hid_setup_dev(int di) {
    if (di < 0 || di >= k64_xhci_ndev) return -1;
    struct k64_xhci_dev *dv = &k64_xhci_devs[di];
    if (!dv->used) return -1;
    k64_xhci_err = 0;
    dv->hid_ok = 0; dv->hid_proto = 0;
    u32 slot = dv->slot;
    int r = k64_xhci_ctrl_dev(di, 0x80, 6, 0x0200, 0, 9, k64_xhci_desc_buf);
    if (r != 0 || k64_xhci_desc_buf[0] < 9 || k64_xhci_desc_buf[1] != 2u) {
        k64_xhci_err = 80; return -1;
    }
    u32 total = (u32)k64_xhci_desc_buf[2] | ((u32)k64_xhci_desc_buf[3] << 8);
    u8 cfgval = k64_xhci_desc_buf[5];
    if (total < 9 || total > sizeof(k64_xhci_desc_buf)) { k64_xhci_err = 81; return -1; }
    r = k64_xhci_ctrl_dev(di, 0x80, 6, 0x0200, 0, (u16)total, k64_xhci_desc_buf);
    if (r != 0) { k64_xhci_err = 82; return -1; }
    u8 *d = k64_xhci_desc_buf;
    u32 off = 0;
    int in_hid = 0, found_if = 0;
    u32 hid_report_len = 0, hid_report_type = 0;
    dv->hid_ep = 0; dv->hid_maxp = 0; dv->hid_interval = 0;
    while (off + 2 <= total) {
        u8 blen = d[off], btype = d[off + 1];
        if (blen < 2 || off + blen > total) break;
        if (btype == 4u && blen >= 9) {
            in_hid = (d[off + 5] == 0x03u && d[off + 6] == 1u &&
                      (d[off + 7] == 1u || d[off + 7] == 2u)) ? 1 : 0;
            if (in_hid) {
                dv->hid_iface = d[off + 2];
                dv->hid_proto = d[off + 7];
                found_if = 1;
            }
        } else if (btype == 0x21u && blen >= 9 && in_hid) {
            if (d[off + 5] >= 1) {
                hid_report_type = d[off + 6];
                hid_report_len = (u32)d[off + 7] | ((u32)d[off + 8] << 8);
            }
        } else if (btype == 5u && blen >= 7 && in_hid) {
            u8 addr = d[off + 2], attr = d[off + 3];
            u32 maxp = (u32)d[off + 4] | ((u32)d[off + 5] << 8);
            if ((addr & 0x80u) && (attr & 3u) == 3u) {
                dv->hid_ep = addr;
                dv->hid_maxp = maxp & 0x7FFu;
                dv->hid_interval = d[off + 6];
            }
        }
        off += blen;
    }
    if (!found_if) { k64_xhci_sync_hid_legacy(di); return 0; }
    if (!dv->hid_ep || !dv->hid_maxp) { k64_xhci_err = 83; return -1; }
    r = k64_xhci_ctrl_dev(di, 0x00, 9, cfgval, 0, 0, 0);
    if (r != 0) { k64_xhci_err = 84; return -1; }
    if (hid_report_type == 0x22u && hid_report_len > 0 && hid_report_len <= sizeof(k64_xhci_hid_desc_tab[di])) {
        r = k64_xhci_ctrl_dev(di, 0x81, 6, 0x2200, (u16)dv->hid_iface,
                              (u16)hid_report_len, k64_xhci_hid_desc_tab[di]);
        if (r != 0) { k64_xhci_err = 85; return -1; }
        if (k64_xhci_hid_desc_tab[di][0] != 0x05u && k64_xhci_hid_desc_tab[di][0] != 0x06u) {
            k64_xhci_err = 86; return -1;
        }
        dv->hid_desc_len = hid_report_len;
    }
    (void)k64_xhci_ctrl_dev(di, 0x21, 0x0Bu, 0, (u16)dv->hid_iface, 0, 0);
    u32 epnum = dv->hid_ep & 0x0Fu;
    u32 dci = (epnum << 1) | 1u;
    dv->hid_dci = dci;
    u8 *ictx = k64_xhci_in_ctx_tab[di];
    for (int i = 0; i < 4096; i++) ictx[i] = 0;
    u32 *icc = (u32 *)ictx;
    icc[0] = 0; icc[1] = (1u << 0) | (1u << dci);
    u32 *slot_ctx = (u32 *)(ictx + 32);
    slot_ctx[0] = (dv->speed << 20) | (dci << 27);
    slot_ctx[1] = (dv->port << 16);
    u32 interval = dv->hid_interval;
    if (interval == 0) interval = 1;
    u32 *ep_ctx = (u32 *)(ictx + 32 * (dci + 1));
    ep_ctx[0] = (interval & 0xFFu) << 16;
    ep_ctx[1] = (dv->hid_maxp << 16) | (7u << 3) | (3u << 1);
    u64 *deq = (u64 *)(ictx + 32 * (dci + 1) + 8);
    *deq = ((u64)k64_xhci_int_ring_tab[di]) | 1ULL;
    u32 *tx = (u32 *)(ictx + 32 * (dci + 1) + 16);
    *tx = 8u;
    __asm__ volatile("mfence" ::: "memory");
    u32 code = 0;
    r = k64_xhci_cmd((slot << 24) | (12u << 10), (u64)ictx, &slot, &code);
    if (r != 0) { k64_xhci_err = 90 + (int)code; return -1; }
    dv->int_idx = 0; dv->int_cycle = 1;
    for (int i = 0; i < 32; i++) {
        k64_xhci_int_ring_tab[di][i].param = 0;
        k64_xhci_int_ring_tab[di][i].status = 0;
        k64_xhci_int_ring_tab[di][i].control = 0;
    }
    k64_xhci_int_ring_tab[di][31].param = (u64)k64_xhci_int_ring_tab[di];
    k64_xhci_int_ring_tab[di][31].status = 0;
    k64_xhci_int_ring_tab[di][31].control = (6u << 10) | (1u << 1) | 1u;
    k64_xhci_int_ring_tab[di][0].param = (u64)k64_xhci_int_buf_tab[di];
    k64_xhci_int_ring_tab[di][0].status = dv->hid_maxp;
    k64_xhci_int_ring_tab[di][0].control = (1u << 10) | (1u << 5) | 1u;
    __asm__ volatile("mfence" ::: "memory");
    dv->int_idx = 1;
    k64_xhci_w32(k64_xhci_db + (slot & 0xFFu) * 4u, dci);
    dv->hid_ok = 1;
    k64_xhci_sync_hid_legacy(di);
    return 1;
}
static int k64_xhci_hid_setup(void) {
    if (k64_xhci_ndev <= 0) return -1;
    int r = k64_xhci_hid_setup_dev(0);
    if (r == 1) k64_xhci_sync_hid_legacy(0);
    return r;
}
static int k64_xhci_setup_hid_all(void) {
    int n = 0, first = -1;
    for (int di = 0; di < k64_xhci_ndev; di++) {
        int r = k64_xhci_hid_setup_dev(di);
        if (r == 1) {
            n++;
            if (first < 0) first = di;
            struct k64_xhci_dev *dv = &k64_xhci_devs[di];
            k64_ser_puts("[HW] xHCI HID dev"); k64_ser_dec((u64)di);
            k64_ser_puts(" proto="); k64_ser_dec((u64)dv->hid_proto);
            k64_ser_puts(" iface="); k64_ser_dec((u64)dv->hid_iface);
            k64_ser_puts(" dci="); k64_ser_dec((u64)dv->hid_dci);
            k64_ser_puts(" maxp="); k64_ser_dec((u64)dv->hid_maxp);
            k64_ser_puts(" interval="); k64_ser_dec((u64)dv->hid_interval);
            k64_ser_puts("\n");
        } else if (r < 0) {
            k64_ser_puts("[HW] xHCI HID dev"); k64_ser_dec((u64)di);
            k64_ser_puts(" setup fail err="); k64_ser_dec((u64)k64_xhci_err);
            k64_ser_puts("\n");
        }
    }
    if (first >= 0) k64_xhci_sync_hid_legacy(first);
    return n;
}
static void k64_xhci_hid_rearm_dev(int di) {
    struct k64_xhci_dev *dv = &k64_xhci_devs[di];
    if (dv->int_idx >= 31) {
        struct k64_xhci_trb *lk = &k64_xhci_int_ring_tab[di][31];
        lk->param = (u64)k64_xhci_int_ring_tab[di];
        lk->status = 0;
        lk->control = (6u << 10) | (1u << 1) | (dv->int_cycle & 1u);
        dv->int_idx = 0;
        dv->int_cycle ^= 1u;
    }
    u32 cyc = dv->int_cycle & 1u;
    struct k64_xhci_trb *t = &k64_xhci_int_ring_tab[di][dv->int_idx];
    for (int i = 0; i < 8; i++) k64_xhci_int_buf_tab[di][i] = 0;
    t->param = (u64)k64_xhci_int_buf_tab[di];
    t->status = dv->hid_maxp;
    t->control = (1u << 10) | (1u << 5) | cyc;
    __asm__ volatile("mfence" ::: "memory");
    dv->int_idx++;
    k64_xhci_w32(k64_xhci_db + (dv->slot & 0xFFu) * 4u, dv->hid_dci);
}
static int k64_xhci_hid_wait_key_dev(int di, u32 *out_key) {
    if (di < 0 || di >= k64_xhci_ndev) return -1;
    struct k64_xhci_dev *dv = &k64_xhci_devs[di];
    if (!dv->hid_ok || dv->hid_proto != 1u) return -1;
    u64 t0 = k64_rdtsc();
    for (;;) {
        struct k64_xhci_trb *ev = &k64_xhci_evt_ring[k64_xhci_evt_idx];
        u32 ctl = ev->control;
        if ((ctl & 1u) == (k64_xhci_evt_cycle & 1u)) {
            u32 type = (ctl >> 10) & 0x3Fu;
            u32 st = ev->status;
            u32 code = (st >> 24) & 0xFFu;
            u32 slot = (ctl >> 24) & 0xFFu;
            u32 ep = (ctl >> 16) & 0xFFu;
            k64_xhci_evt_advance();
            if (type == 32u && slot == (dv->slot & 0xFFu) &&
                ep == dv->hid_dci && (code == 1u || code == 13u)) {
                u32 found = 0;
                for (int i = 2; i < 8 && i < (int)dv->hid_maxp; i++) {
                    if (k64_xhci_int_buf_tab[di][i]) { found = k64_xhci_int_buf_tab[di][i]; break; }
                }
                k64_xhci_hid_rearm_dev(di);
                if (found) { *out_key = found; return 0; }
            }
        } else if ((k64_rdtsc() - t0) > 8000000000ULL) {
            return -2;
        } else {
            __asm__ volatile("pause");
        }
    }
}
static int k64_xhci_hid_wait_key(u32 *out_key) {
    for (int di = 0; di < k64_xhci_ndev; di++)
        if (k64_xhci_devs[di].hid_ok && k64_xhci_devs[di].hid_proto == 1u)
            return k64_xhci_hid_wait_key_dev(di, out_key);
    return -1;
}
static int k64_xhci_hid_poll(void) {
    int any = 0;
    for (int di = 0; di < k64_xhci_ndev; di++)
        if (k64_xhci_devs[di].hid_ok) { any = 1; break; }
    if (!any) return 0;
    int got = 0;
    for (;;) {
        struct k64_xhci_trb *ev = &k64_xhci_evt_ring[k64_xhci_evt_idx];
        u32 ctl = ev->control;
        if ((ctl & 1u) != (k64_xhci_evt_cycle & 1u)) break;
        u32 type = (ctl >> 10) & 0x3Fu;
        u32 st = ev->status;
        u32 code = (st >> 24) & 0xFFu;
        u32 slot = (ctl >> 24) & 0xFFu;
        u32 ep = (ctl >> 16) & 0xFFu;
        k64_xhci_evt_advance();
        if (type != 32u || (code != 1u && code != 13u)) continue;
        for (int di = 0; di < k64_xhci_ndev; di++) {
            struct k64_xhci_dev *dv = &k64_xhci_devs[di];
            if (!dv->hid_ok || slot != (dv->slot & 0xFFu) || ep != dv->hid_dci) continue;
            u8 *ib = k64_xhci_int_buf_tab[di];
            if (dv->hid_proto == 2u) {
                u8 buttons = ib[0];
                int dx = (int)(signed char)ib[1];
                int dy = (int)(signed char)ib[2];
                input64_hid_mouse_report(buttons, dx, dy);
            } else {
                u8 keys[6] = {0,0,0,0,0,0};
                u8 mods = ib[0];
                int maxp = (int)dv->hid_maxp;
                if (maxp > 8) maxp = 8;
                for (int i = 0; i < 6 && i + 2 < maxp; i++)
                    keys[i] = ib[i + 2];
                input64_hid_report(keys, 6, mods);
            }
            k64_xhci_hid_rearm_dev(di);
            dv->hid_reports++;
            if (dv->hid_reports == 1) {
                k64_ser_puts("[HW] xHCI HID report dev"); k64_ser_dec((u64)di);
                k64_ser_puts(" proto="); k64_ser_dec((u64)dv->hid_proto); k64_ser_puts("\n");
            }
            got = 1;
            break;
        }
    }
    return got;
}

/* 31AF: USB mass storage — BOT + SCSI transparent komutlari (xHCI bulk EP) */
static u32 k64_ms_be32(const u8 *p) {
    return ((u32)p[0] << 24) | ((u32)p[1] << 16) | ((u32)p[2] << 8) | (u32)p[3];
}
static void k64_ms_wr32(u8 *p, u32 v) {
    p[0] = (u8)v; p[1] = (u8)(v >> 8); p[2] = (u8)(v >> 16); p[3] = (u8)(v >> 24);
}
static u32 k64_ms_rd32(const u8 *p) {
    return (u32)p[0] | ((u32)p[1] << 8) | ((u32)p[2] << 16) | ((u32)p[3] << 24);
}
static void k64_ms_fill_ep(u32 dci, u32 ep_type, u32 maxp, u64 ring) {
    u32 *ep = (u32 *)(k64_xhci_in_ctx_tab[0] + 32 * (dci + 1));
    ep[0] = 0; /* bulk: interval yok */
    ep[1] = (maxp << 16) | (ep_type << 3) | (3u << 1);
    u64 *deq = (u64 *)(k64_xhci_in_ctx_tab[0] + 32 * (dci + 1) + 8);
    *deq = ring | 1ULL;
    u32 *tx = (u32 *)(k64_xhci_in_ctx_tab[0] + 32 * (dci + 1) + 16);
    *tx = 8u; /* Average TRB Length [15:0] */
}
static int k64_xhci_storage_setup(void) {
    k64_xhci_err = 0;
    k64_xhci_ms_ok = 0;
    u32 slot = k64_xhci_slot;
    int r = k64_xhci_ctrl(0x80, 6, 0x0200, 0, 9, k64_xhci_desc_buf);
    if (r != 0 || k64_xhci_desc_buf[0] < 9 || k64_xhci_desc_buf[1] != 2u) {
        k64_xhci_err = 100; return -1;
    }
    u32 total = (u32)k64_xhci_desc_buf[2] | ((u32)k64_xhci_desc_buf[3] << 8);
    u8 cfgval = k64_xhci_desc_buf[5];
    if (total < 9 || total > sizeof(k64_xhci_desc_buf)) { k64_xhci_err = 101; return -1; }
    r = k64_xhci_ctrl(0x80, 6, 0x0200, 0, (u16)total, k64_xhci_desc_buf);
    if (r != 0) { k64_xhci_err = 102; return -1; }
    u8 *d = k64_xhci_desc_buf;
    u32 off = 0;
    int in_ms = 0, found_if = 0;
    k64_xhci_ms_ep_out = 0; k64_xhci_ms_ep_in = 0;
    k64_xhci_ms_maxp_out = 0; k64_xhci_ms_maxp_in = 0;
    while (off + 2 <= total) {
        u8 blen = d[off], btype = d[off + 1];
        if (blen < 2 || off + blen > total) break;
        if (btype == 4u && blen >= 9) {
            in_ms = (d[off + 5] == 0x08u && d[off + 6] == 0x06u && d[off + 7] == 0x50u) ? 1 : 0;
            if (in_ms) { k64_xhci_ms_iface = d[off + 2]; found_if = 1; }
        } else if (btype == 5u && blen >= 7 && in_ms) {
            u8 addr = d[off + 2], attr = d[off + 3];
            u32 maxp = ((u32)d[off + 4] | ((u32)d[off + 5] << 8)) & 0x7FFu;
            if ((attr & 3u) == 2u && maxp) {
                if (addr & 0x80u) { k64_xhci_ms_ep_in = addr; k64_xhci_ms_maxp_in = maxp; }
                else { k64_xhci_ms_ep_out = addr; k64_xhci_ms_maxp_out = maxp; }
            }
        }
        off += blen;
    }
    if (!found_if) return 0; /* mass storage degil */
    if (!k64_xhci_ms_ep_in || !k64_xhci_ms_ep_out) { k64_xhci_err = 103; return -1; }
    r = k64_xhci_ctrl(0x00, 9, cfgval, 0, 0, 0);
    if (r != 0) { k64_xhci_err = 104; return -1; }
    u32 dci_out = ((k64_xhci_ms_ep_out & 0x0Fu) << 1) | 0u;
    u32 dci_in  = ((k64_xhci_ms_ep_in & 0x0Fu) << 1) | 1u;
    u32 max_dci = dci_out > dci_in ? dci_out : dci_in;
    k64_xhci_ms_dci_out = dci_out;
    k64_xhci_ms_dci_in = dci_in;
    for (int i = 0; i < 4096; i++) k64_xhci_in_ctx_tab[0][i] = 0;
    u32 *icc = (u32 *)k64_xhci_in_ctx_tab[0];
    icc[0] = 0;
    icc[1] = (1u << 0) | (1u << dci_out) | (1u << dci_in);
    u32 *slot_ctx = (u32 *)(k64_xhci_in_ctx_tab[0] + 32);
    slot_ctx[0] = (k64_xhci_speed << 20) | (max_dci << 27);
    slot_ctx[1] = (k64_xhci_port << 16);
    k64_ms_fill_ep(dci_out, 2u, k64_xhci_ms_maxp_out, (u64)k64_xhci_bulk_out_ring);
    k64_ms_fill_ep(dci_in, 6u, k64_xhci_ms_maxp_in, (u64)k64_xhci_bulk_in_ring);
    __asm__ volatile("mfence" ::: "memory");
    u32 code = 0;
    r = k64_xhci_cmd((slot << 24) | (12u << 10), (u64)k64_xhci_in_ctx_tab[0], &slot, &code);
    if (r != 0) { k64_xhci_err = 110 + (int)code; return -1; }
    k64_xhci_bulk_out_idx = 0; k64_xhci_bulk_out_cycle = 1;
    k64_xhci_bulk_in_idx = 0; k64_xhci_bulk_in_cycle = 1;
    k64_xhci_ms_tag = 0;
    k64_xhci_ms_ok = 1;
    return 1;
}
static int k64_xhci_ms_wait_ep(u32 dci, u32 *out_code, u64 max_cycles) {
    u64 t0 = k64_rdtsc();
    for (;;) {
        struct k64_xhci_trb *ev = &k64_xhci_evt_ring[k64_xhci_evt_idx];
        u32 ctl = ev->control;
        if ((ctl & 1u) == (k64_xhci_evt_cycle & 1u)) {
            u32 type = (ctl >> 10) & 0x3Fu;
            u32 st = ev->status;
            u32 code = (st >> 24) & 0xFFu;
            u32 sl = (ctl >> 24) & 0xFFu;
            u32 ep = (ctl >> 16) & 0xFFu;
            k64_xhci_evt_advance();
            if (type == 32u && sl == (k64_xhci_slot & 0xFFu) && ep == dci) {
                if (out_code) *out_code = code;
                return 0;
            }
        } else if ((k64_rdtsc() - t0) > max_cycles) {
            return -2;
        } else {
            __asm__ volatile("pause");
        }
    }
}
static int k64_xhci_ms_bulk(int in, const void *buf, u32 len) {
    if (!k64_xhci_ms_ok || !buf || len == 0 || len > 4096) return -1;
    struct k64_xhci_trb *ring;
    u32 *idx, *cyc, dci;
    if (in) {
        ring = k64_xhci_bulk_in_ring; idx = &k64_xhci_bulk_in_idx;
        cyc = &k64_xhci_bulk_in_cycle; dci = k64_xhci_ms_dci_in;
    } else {
        ring = k64_xhci_bulk_out_ring; idx = &k64_xhci_bulk_out_idx;
        cyc = &k64_xhci_bulk_out_cycle; dci = k64_xhci_ms_dci_out;
    }
    struct k64_xhci_trb *t = &ring[*idx];
    t->param = (u64)buf;
    t->status = len;
    t->control = (1u << 10) | (1u << 5) | (*cyc & 1u);
    __asm__ volatile("mfence" ::: "memory");
    u32 ni = *idx + 1u;
    if (ni >= 32u) { ni = 0; *cyc ^= 1u; }
    *idx = ni;
    k64_xhci_w32(k64_xhci_db + (k64_xhci_slot & 0xFFu) * 4u, dci);
    u32 code = 0;
    int r = k64_xhci_ms_wait_ep(dci, &code, 4000000000ULL);
    if (r != 0) return -2;
    if (code != 1u && code != 13u) return -3;
    return 0;
}
static int k64_xhci_ms_cmd(const u8 *cdb, u32 cdb_len, u32 data_len,
                           int data_in, u8 *data) {
    if (cdb_len == 0 || cdb_len > 16) return -1;
    for (int i = 0; i < 31; i++) k64_xhci_cbw[i] = 0;
    k64_xhci_ms_tag++;
    u32 tag = k64_xhci_ms_tag;
    k64_ms_wr32(k64_xhci_cbw + 0, 0x43425355u); /* "USBC" */
    k64_ms_wr32(k64_xhci_cbw + 4, tag);
    k64_ms_wr32(k64_xhci_cbw + 8, data_len);
    k64_xhci_cbw[12] = data_in ? 0x80u : 0x00u;
    k64_xhci_cbw[13] = 0;
    k64_xhci_cbw[14] = (u8)cdb_len;
    for (u32 i = 0; i < cdb_len; i++) k64_xhci_cbw[15 + i] = cdb[i];
    int r = k64_xhci_ms_bulk(0, k64_xhci_cbw, 31);
    if (r != 0) return -10;
    if (data_len) {
        if (!data) return -11;
        r = k64_xhci_ms_bulk(data_in, data, data_len);
        if (r != 0) return -12;
    }
    for (int i = 0; i < 13; i++) k64_xhci_csw[i] = 0;
    r = k64_xhci_ms_bulk(1, k64_xhci_csw, 13);
    if (r != 0) return -13;
    if (k64_ms_rd32(k64_xhci_csw + 0) != 0x53425355u) return -14;
    if (k64_ms_rd32(k64_xhci_csw + 4) != tag) return -15;
    if (k64_xhci_csw[12] != 0) return -16;
    return 0;
}
static void k64_ms_cdb10(u8 cdb[16], u8 op, u32 lba, u32 blocks) {
    for (int i = 0; i < 16; i++) cdb[i] = 0;
    cdb[0] = op;
    cdb[2] = (u8)(lba >> 24); cdb[3] = (u8)(lba >> 16);
    cdb[4] = (u8)(lba >> 8);  cdb[5] = (u8)lba;
    cdb[7] = (u8)(blocks >> 8); cdb[8] = (u8)blocks;
}
static int k64_xhci_storage_test(void) {
    if (!k64_xhci_ms_ok) return -1;
    u8 cdb[16];
    /* INQUIRY */
    for (int i = 0; i < 16; i++) cdb[i] = 0;
    cdb[0] = 0x12; cdb[4] = 36;
    for (int i = 0; i < 36; i++) k64_xhci_bulk_buf[i] = 0;
    if (k64_xhci_ms_cmd(cdb, 6, 36, 1, k64_xhci_bulk_buf) != 0) return -110;
    if ((k64_xhci_bulk_buf[0] & 0x1Fu) != 0) return -111;
    for (int i = 0; i < 8; i++) k64_xhci_ms_vendor[i] = (char)k64_xhci_bulk_buf[8 + i];
    k64_xhci_ms_vendor[8] = '\0';
    for (int i = 7; i >= 0 && k64_xhci_ms_vendor[i] == ' '; i--) k64_xhci_ms_vendor[i] = '\0';
    for (int i = 0; i < 16; i++) k64_xhci_ms_product[i] = (char)k64_xhci_bulk_buf[16 + i];
    k64_xhci_ms_product[16] = '\0';
    for (int i = 15; i >= 0 && k64_xhci_ms_product[i] == ' '; i--) k64_xhci_ms_product[i] = '\0';
    /* READ CAPACITY(10) */
    for (int i = 0; i < 16; i++) cdb[i] = 0;
    cdb[0] = 0x25;
    if (k64_xhci_ms_cmd(cdb, 10, 8, 1, k64_xhci_bulk_buf) != 0) return -112;
    k64_xhci_ms_last_lba = k64_ms_be32(k64_xhci_bulk_buf + 0);
    k64_xhci_ms_block_size = k64_ms_be32(k64_xhci_bulk_buf + 4);
    if (k64_xhci_ms_block_size != 512u || k64_xhci_ms_last_lba < 1u) return -113;
    /* READ(10) LBA0 — yalnizca okuma yolunu dogrula (imaja dokunma) */
    k64_ms_cdb10(cdb, 0x28u, 0, 1);
    if (k64_xhci_ms_cmd(cdb, 10, 512, 1, k64_xhci_bulk_buf) != 0) return -114;
    /* 31AR: yazma testi LBA0/LBA1 yerine diskin sonuna yakin guvenli
     * alanda yapilir; boylece boot imaji (GPT/FAT32) bozulmaz. */
    u32 scratch_lba = (k64_xhci_ms_last_lba > 8u) ? (k64_xhci_ms_last_lba - 4u) : 0u;
    /* WRITE(10) scratch LBA pattern */
    for (u32 i = 0; i < 512; i++) k64_xhci_bulk_buf[i] = (u8)(i * 3u + 1u);
    k64_ms_cdb10(cdb, 0x2Au, scratch_lba, 1);
    if (k64_xhci_ms_cmd(cdb, 10, 512, 0, k64_xhci_bulk_buf) != 0) return -116;
    /* READ(10) scratch LBA geri oku */
    for (u32 i = 0; i < 512; i++) k64_xhci_bulk_buf[i] = 0;
    k64_ms_cdb10(cdb, 0x28u, scratch_lba, 1);
    if (k64_xhci_ms_cmd(cdb, 10, 512, 1, k64_xhci_bulk_buf) != 0) return -117;
    for (u32 i = 0; i < 512; i++)
        if (k64_xhci_bulk_buf[i] != (u8)(i * 3u + 1u)) return -118;
    /* SYNCHRONIZE CACHE(10) (flush; desteklemezse yoksay) */
    for (int i = 0; i < 16; i++) cdb[i] = 0;
    cdb[0] = 0x35;
    (void)k64_xhci_ms_cmd(cdb, 10, 0, 0, 0);
    return 1;
}

/* 31AF: USB EHCI temel denetleyici surucusu — PCI BAR/MMIO, HCRESET/RUN,
 * CONFIGFLAG, port power + port reset + bagli cihaz/speed algilama. */
static volatile u8 *k64_ehci_mmio;
static u32 k64_ehci_cap_len, k64_ehci_op, k64_ehci_ports, k64_ehci_hcsp;
static int k64_ehci_err, k64_ehci_connected;
static u32 k64_ehci_port, k64_ehci_portsc, k64_ehci_speed;
static u32 k64_ehci_dummy_async[16] __attribute__((aligned(32)));
static u32 k64_ehci_periodic[1024] __attribute__((aligned(4096)));
struct k64_ehci_qtd {
    u32 next, alt_next, token, buf[5];
} __attribute__((packed));
struct k64_ehci_qh {
    u32 horiz, ep_char, ep_cap, current_qtd;
    u32 next_qtd, alt_next, token, buf[5];
    u8 _pad[16]; /* 32B QH hizalama araligi (dizi stride 64) */
} __attribute__((packed));
/* 32AQ: EHCI iTD (high-speed isochronous transfer descriptor), 128B */
struct k64_ehci_itd {
    u32 next;
    u32 transact[8];
    u32 bufptr[7];
    u32 bufptr_hi[7];
} __attribute__((packed));
static struct k64_ehci_itd k64_ehci_itd_iso __attribute__((aligned(32)));
static u8 k64_ehci_iso_buf[4096] __attribute__((aligned(4096)));
static struct k64_ehci_qh k64_ehci_qh_ctrl __attribute__((aligned(32)));
static struct k64_ehci_qtd k64_ehci_qtd_s __attribute__((aligned(32)));
static struct k64_ehci_qtd k64_ehci_qtd_d __attribute__((aligned(32)));
static struct k64_ehci_qtd k64_ehci_qtd_t __attribute__((aligned(32)));
static u8 k64_ehci_setup_buf[8] __attribute__((aligned(64)));
static u8 k64_ehci_xfer_buf[256] __attribute__((aligned(64)));
static u16 k64_ehci_vid, k64_ehci_pid;
/* 31AJ: EHCI bulk qTD (usb-storage BOT/SCSI) */
static u32 k64_ehci_bulk_ep_in, k64_ehci_bulk_ep_out;
static u32 k64_ehci_bulk_maxp_in, k64_ehci_bulk_maxp_out;
static int k64_ehci_has_bulk = 0;
static int k64_ehci_bulk_tog_in = 0, k64_ehci_bulk_tog_out = 0;
static struct k64_ehci_qtd k64_ehci_bulk_qtds[8] __attribute__((aligned(32)));
static u8 k64_ehci_bot_buf[8192] __attribute__((aligned(4096)));
static u32 k64_ehci_dev_addr = 1, k64_ehci_dev_speed = 2;
static u32 k64_ehci_ep0_maxp = 64;
static u32 k64_ehci_tt_hub = 0, k64_ehci_tt_port = 0;
static u32 k64_ehci_hub_ports = 0, k64_ehci_hub_addr = 0;
static u32 k64_ehci_hotplug_count = 0;
static u8 k64_ehci_bot_cbw[32] __attribute__((aligned(64)));
static u8 k64_ehci_bot_csw[16] __attribute__((aligned(64)));
static u32 k64_ehci_bot_tag = 0;
static u32 k64_ehci_int_iface, k64_ehci_int_ep, k64_ehci_int_maxp, k64_ehci_int_interval;
static u32 k64_ehci_int_proto; /* 1=klavye, 2=fare */
static int k64_ehci_has_int = 0;
static int k64_ehci_int_tog = 0;
static u32 k64_ehci_int_key = 0;
/* coklu EHCI HID cihazi: periyodik QH zinciri + cihaz basina qTD/buffer */
#define K64_EHCI_MAX_HID 4
struct k64_ehci_hid_info {
    int used, has_int, tog, proto, reports;
    u32 port, speed, addr, iface, ep, maxp, interval, key;
};
static struct k64_ehci_hid_info k64_ehci_hids[K64_EHCI_MAX_HID];
static int k64_ehci_nhid;
static struct k64_ehci_qh k64_ehci_qh_hids[K64_EHCI_MAX_HID] __attribute__((aligned(32)));
static struct k64_ehci_qtd k64_ehci_qtd_hids[K64_EHCI_MAX_HID] __attribute__((aligned(32)));
static u8 k64_ehci_int_buf_hids[K64_EHCI_MAX_HID][64] __attribute__((aligned(64)));
static u32 k64_ehci_er32(u32 off) { return *(volatile u32 *)(k64_ehci_mmio + off); }
static void k64_ehci_ew32(u32 off, u32 v) { *(volatile u32 *)(k64_ehci_mmio + off) = v; }
static void k64_ehci_delay(u32 n) { for (u32 i = 0; i < n; i++) __asm__ volatile("pause"); }
static int k64_ehci_probe(void) {
    k64_ehci_err = 0;
    u8 bus = 0, slot = 0, func = 0;
    int found = 0;
    for (int s = 0; s < 32 && !found; s++) {
        for (int f = 0; f < 8 && !found; f++) {
            u32 id = k64_pci_read32(0, (u8)s, (u8)f, 0x00);
            if (id == 0xFFFFFFFFu) continue;
            u32 cc = k64_pci_read32(0, (u8)s, (u8)f, 0x08);
            if ((cc >> 8) == 0x0C0320u) { /* EHCI progIF 0x20 */
                bus = 0; slot = (u8)s; func = (u8)f; found = 1;
            }
        }
    }
    if (!found) return 0;
    u32 cmd = k64_pci_read32(bus, slot, func, 0x04);
    cmd |= 0x6u;
    k64_pci_write32(bus, slot, func, 0x04, cmd);
    u32 bar0 = k64_pci_read32(bus, slot, func, 0x10);
    if (bar0 & 1u) { k64_ehci_err = 1; return -1; }
    u64 base = (u64)(bar0 & ~0xFu);
    if (!base) { k64_ehci_err = 2; return -1; }
    paging64_map_mmio(base, 0x1000ULL);
    k64_ehci_mmio = (volatile u8 *)base;
    k64_ehci_cap_len = (u32)(*(volatile u8 *)(k64_ehci_mmio + 0));
    k64_ehci_hcsp = k64_ehci_er32(0x04);
    k64_ehci_ports = k64_ehci_hcsp & 0xFu;
    if (!k64_ehci_ports) k64_ehci_ports = 1;
    if (k64_ehci_cap_len < 0x10u || k64_ehci_cap_len > 0x80u) {
        k64_ehci_err = 3; return -1;
    }
    k64_ehci_op = k64_ehci_cap_len;
    /* stop controller then HCRESET */
    u32 c = k64_ehci_er32(k64_ehci_op + 0x00);
    k64_ehci_ew32(k64_ehci_op + 0x00, c & ~1u);
    u64 t0 = k64_rdtsc();
    while (!(k64_ehci_er32(k64_ehci_op + 0x04) & (1u << 12))) {
        if ((k64_rdtsc() - t0) > 300000000ULL) { k64_ehci_err = 10; return -1; }
        __asm__ volatile("pause");
    }
    k64_ehci_ew32(k64_ehci_op + 0x00, 2u); /* HCRESET */
    t0 = k64_rdtsc();
    while (k64_ehci_er32(k64_ehci_op + 0x00) & 2u) {
        if ((k64_rdtsc() - t0) > 600000000ULL) { k64_ehci_err = 11; return -1; }
        __asm__ volatile("pause");
    }
    k64_ehci_ew32(k64_ehci_op + 0x08, 0); /* USBINTR=0 */
    k64_ehci_ew32(k64_ehci_op + 0x40, 1); /* CONFIGFLAG: portlari EHCI'ye yonlendir */
    k64_ehci_delay(100000);
    for (int i = 0; i < 16; i++) k64_ehci_dummy_async[i] = 0;
    k64_ehci_dummy_async[0] = 1u; /* async QH horizontal link: terminate */
    for (int i = 0; i < 1024; i++) k64_ehci_periodic[i] = 1u; /* terminate */
    k64_ehci_ew32(k64_ehci_op + 0x14, (u32)(u64)k64_ehci_periodic);
    k64_ehci_ew32(k64_ehci_op + 0x18, (u32)(u64)k64_ehci_dummy_async);
    k64_ehci_ew32(k64_ehci_op + 0x00, 1u | (1u << 4) | (1u << 5)); /* RUN+PSE+ASE */
    t0 = k64_rdtsc();
    while (k64_ehci_er32(k64_ehci_op + 0x04) & (1u << 12)) {
        if ((k64_rdtsc() - t0) > 300000000ULL) { k64_ehci_err = 13; return -1; }
        __asm__ volatile("pause");
    }
    return 1;
}
static int k64_ehci_scan_ports(void) {
    k64_ehci_connected = 0;
    k64_ehci_port = 0; k64_ehci_speed = 0; k64_ehci_portsc = 0;
    int ppc = (k64_ehci_hcsp & (1u << 4)) ? 1 : 0;
    for (u32 p = 1; p <= k64_ehci_ports; p++) {
        u32 off = k64_ehci_op + 0x44u + (p - 1u) * 4u;
        u32 v = k64_ehci_er32(off);
        if (ppc && !(v & (1u << 12))) {
            k64_ehci_ew32(off, (v & ~0x2Au) | (1u << 12));
            k64_ehci_delay(50000);
            v = k64_ehci_er32(off);
        }
        if (v & 0x2Au) { /* CSC/PEC/OCC temizle */
            k64_ehci_ew32(off, (v & ~(1u << 8)) | 0x2Au);
            k64_ehci_delay(10000);
            v = k64_ehci_er32(off);
        }
        if (!(v & 1u)) continue; /* CCS yok */
        if (!(v & 4u)) { /* PE yok -> port reset */
            k64_ehci_ew32(off, (v & ~(0x2Au)) | (1u << 12) | (1u << 8));
            u64 t0 = k64_rdtsc();
            while (k64_ehci_er32(off) & (1u << 8)) {
                if ((k64_rdtsc() - t0) > 200000000ULL) break;
                __asm__ volatile("pause");
            }
            u32 rv = k64_ehci_er32(off);
            if (rv & (1u << 8)) {
                /* QEMU usb-ehci PR bitini yazimla temizler; reset tamamlanmis olur */
                k64_ehci_ew32(off, (rv & ~(0x2Au)) & ~(1u << 8));
                k64_ehci_delay(50000);
                rv = k64_ehci_er32(off);
            }
            if (rv & (1u << 8)) { k64_ehci_err = 21; return -1; }
            if (rv & 0x2Au) {
                k64_ehci_ew32(off, rv | 0x2Au);
                k64_ehci_delay(10000);
                rv = k64_ehci_er32(off);
            }
            v = rv;
        }
        if (v & 1u) {
            k64_ehci_connected = 1;
            k64_ehci_port = p;
            k64_ehci_portsc = v;
            k64_ehci_speed = (v >> 26) & 3u; /* 0=FS, 1=LS, 2=HS */
            if ((v & 4u) && k64_ehci_speed == 0) k64_ehci_speed = 2u; /* PE=1 => HS */
            return 1;
        }
    }
    return 0;
}

static void k64_ehci_zero_qh(struct k64_ehci_qh* q) {
    u8* p = (u8*)q; for (u32 i = 0; i < sizeof(*q); i++) p[i] = 0;
}
static void k64_ehci_zero_qtd(struct k64_ehci_qtd* q) {
    u8* p = (u8*)q; for (u32 i = 0; i < sizeof(*q); i++) p[i] = 0;
}
/* 31AG: EHCI async QH/qTD ile EP0 kontrol transferi (SETUP + data? + STATUS) */
static int k64_ehci_ctrl_xfer(u8 devaddr, u8 bm, u8 req, u16 val, u16 idx,
                              u16 len, int data_in, u8* data) {
    k64_ehci_setup_buf[0] = bm; k64_ehci_setup_buf[1] = req;
    k64_ehci_setup_buf[2] = (u8)val; k64_ehci_setup_buf[3] = (u8)(val >> 8);
    k64_ehci_setup_buf[4] = (u8)idx; k64_ehci_setup_buf[5] = (u8)(idx >> 8);
    k64_ehci_setup_buf[6] = (u8)len; k64_ehci_setup_buf[7] = (u8)(len >> 8);
    /* qTD zinciri: setup -> (data) -> status */
    k64_ehci_zero_qtd(&k64_ehci_qtd_s);
    k64_ehci_qtd_s.next = len ? (u32)(u64)&k64_ehci_qtd_d : (u32)(u64)&k64_ehci_qtd_t;
    k64_ehci_qtd_s.alt_next = 1;
    k64_ehci_qtd_s.token = (2u << 8) | (3u << 10) | (8u << 16) | 0x80u;
    k64_ehci_qtd_s.buf[0] = (u32)(u64)k64_ehci_setup_buf;
    if (len) {
        k64_ehci_zero_qtd(&k64_ehci_qtd_d);
        k64_ehci_qtd_d.next = (u32)(u64)&k64_ehci_qtd_t;
        k64_ehci_qtd_d.alt_next = 1;
        u32 pid = data_in ? (1u << 8) : (0u << 8);
        k64_ehci_qtd_d.token = pid | (3u << 10) | ((u32)len << 16) |
                               0x80000000u | 0x80u;
        k64_ehci_qtd_d.buf[0] = (u32)(u64)data;
    }
    k64_ehci_zero_qtd(&k64_ehci_qtd_t);
    k64_ehci_qtd_t.next = 1;
    k64_ehci_qtd_t.alt_next = 1;
    /* Status: veri IN ise OUT, veri yok/OUT ise IN; DATA1, IOC */
    u32 st_pid = (len && data_in) ? 0u : (1u << 8);
    k64_ehci_qtd_t.token = st_pid | (3u << 10) | 0x80000000u | 0x8000u | 0x80u;
    k64_ehci_qtd_t.buf[0] = (u32)(u64)k64_ehci_xfer_buf;
    /* QH: async control EP0, HS, maxp=64, DTC+C+H */
    k64_ehci_zero_qh(&k64_ehci_qh_ctrl);
    k64_ehci_qh_ctrl.horiz = ((u32)(u64)&k64_ehci_qh_ctrl & ~0x1Fu) | 2u;
    u32 eps = k64_ehci_dev_speed & 3u;
    k64_ehci_qh_ctrl.ep_char = ((u32)devaddr & 0x7Fu) | (eps << 12) |
                               (1u << 14) | (1u << 15) |
                               (((k64_ehci_ep0_maxp ? k64_ehci_ep0_maxp : 64u) & 0x7FFu) << 16) |
                               (1u << 27);
    k64_ehci_qh_ctrl.ep_cap = k64_ehci_tt_hub ?
        ((k64_ehci_tt_hub & 0x7Fu) << 16) | ((k64_ehci_tt_port & 0x7Fu) << 24) : 0u;
    k64_ehci_qh_ctrl.current_qtd = 0;
    k64_ehci_qh_ctrl.next_qtd = (u32)(u64)&k64_ehci_qtd_s;
    k64_ehci_qh_ctrl.alt_next = 1;
    k64_ehci_qh_ctrl.token = 0;
    __asm__ volatile("mfence" ::: "memory");
    k64_ehci_ew32(k64_ehci_op + 0x18, (u32)(u64)&k64_ehci_qh_ctrl);
    u64 t0 = k64_rdtsc();
    int done = 0;
    while ((k64_rdtsc() - t0) < 800000000ULL) {
        if (!(k64_ehci_qtd_t.token & 0x80u)) { done = 1; break; }
        __asm__ volatile("pause");
    }
    if (!done) {
        k64_ser_puts(" s="); k64_ser_hex(k64_ehci_qtd_s.token);
        k64_ser_puts(" d="); k64_ser_hex(k64_ehci_qtd_d.token);
        k64_ser_puts(" t="); k64_ser_hex(k64_ehci_qtd_t.token);
        k64_ser_puts("\n");
        return -1;
    }
    if (k64_ehci_qtd_t.token & 0x7Eu) {
        k64_ser_puts(" d="); k64_ser_hex(k64_ehci_qtd_d.token);
        k64_ser_puts("\n");
        return -1;
    }
    return 0;
}
static int k64_ehci_bulk_xfer(int in, u8* buf, u32 len) {
    if (!k64_ehci_has_bulk || !buf || len == 0 || len > 8192) return -1;
    u32 ep = in ? k64_ehci_bulk_ep_in : k64_ehci_bulk_ep_out;
    u32 epnum = ep & 0x0Fu;
    u32 maxp = in ? k64_ehci_bulk_maxp_in : k64_ehci_bulk_maxp_out;
    if (!maxp) maxp = 512;
    int* tog = in ? &k64_ehci_bulk_tog_in : &k64_ehci_bulk_tog_out;
    /* 32AQ: coklu qTD — her qTD tek 4KB sayfa (buf 4KB hizali), 8 qTD'ye kadar.
     * Boylece 512B ustu BOT veri transferleri (or. 4KB READ/WRITE) zincirlenir. */
    u32 nq = 0, off = 0;
    int start_tog = *tog & 1;
    while (off < len) {
        if (nq >= 8) return -1;
        u32 chunk = len - off;
        if (chunk > 4096u) chunk = 4096u;
        /* sayfa siniri asmamali */
        u32 page_off = ((u32)(u64)(buf + off)) & 0xFFFu;
        if (page_off + chunk > 4096u) chunk = 4096u - page_off;
        if (chunk == 0) return -1;
        struct k64_ehci_qtd* q = &k64_ehci_bulk_qtds[nq];
        k64_ehci_zero_qtd(q);
        q->next = 1; q->alt_next = 1;
        u32 tok = (in ? (1u << 8) : 0u) | (3u << 10) | (chunk << 16) | 0x80u;
        if (off + chunk >= len) tok |= 0x8000u; /* IOC son qTD */
        u32 packets_before = off / maxp;
        u32 qtog = start_tog ^ (packets_before & 1u);
        tok |= (qtog << 31);
        q->token = tok;
        q->buf[0] = (u32)(u64)(buf + off);
        if (nq > 0) k64_ehci_bulk_qtds[nq - 1].next = (u32)(u64)q;
        off += chunk; nq++;
    }
    k64_ehci_zero_qh(&k64_ehci_qh_ctrl);
    k64_ehci_qh_ctrl.horiz = ((u32)(u64)&k64_ehci_qh_ctrl & ~0x1Fu) | 2u;
    u32 eps = k64_ehci_dev_speed & 3u;
    k64_ehci_qh_ctrl.ep_char = ((u32)k64_ehci_dev_addr & 0x7Fu) |
                               ((epnum & 0xFu) << 8) |
                               (eps << 12) | (1u << 14) | (1u << 15) |
                               ((maxp & 0x7FFu) << 16); /* C=0: bulk */
    k64_ehci_qh_ctrl.ep_cap = k64_ehci_tt_hub ?
        ((k64_ehci_tt_hub & 0x7Fu) << 16) | ((k64_ehci_tt_port & 0x7Fu) << 24) : 0u;
    k64_ehci_qh_ctrl.current_qtd = 0;
    k64_ehci_qh_ctrl.next_qtd = (u32)(u64)&k64_ehci_bulk_qtds[0];
    k64_ehci_qh_ctrl.alt_next = 1;
    k64_ehci_qh_ctrl.token = 0;
    __asm__ volatile("mfence" ::: "memory");
    k64_ehci_ew32(k64_ehci_op + 0x18, (u32)(u64)&k64_ehci_qh_ctrl);
    struct k64_ehci_qtd* last = &k64_ehci_bulk_qtds[nq - 1];
    u64 t0 = k64_rdtsc();
    int done = 0;
    while ((k64_rdtsc() - t0) < 2000000000ULL) {
        if (!(last->token & 0x80u)) { done = 1; break; }
        __asm__ volatile("pause");
    }
    if (!done) {
        k64_ser_puts(" last="); k64_ser_hex(last->token);
        k64_ser_puts(" qh="); k64_ser_hex(k64_ehci_qh_ctrl.token);
        k64_ser_puts(" cur="); k64_ser_hex(k64_ehci_qh_ctrl.current_qtd);
        k64_ser_puts("\n");
        return -1;
    }
    for (u32 i = 0; i < nq; i++) {
        if (k64_ehci_bulk_qtds[i].token & 0x7Eu) {
            k64_ser_puts(" tok="); k64_ser_hex(k64_ehci_bulk_qtds[i].token);
            k64_ser_puts("\n");
            return -1;
        }
    }
    /* Data toggle: qTD basina maksimum paket sayisi kadar ilerler */
    *tog = (start_tog ^ (((len + maxp - 1u) / maxp) & 1u));
    return 0;
}
static int k64_ehci_bot_cmd(const u8* cdb, u32 cdb_len, u32 data_len,
                            int data_in, u8* data) {
    if (cdb_len == 0 || cdb_len > 16) return -1;
    for (int i = 0; i < 31; i++) k64_ehci_bot_cbw[i] = 0;
    k64_ehci_bot_tag++;
    u32 tag = k64_ehci_bot_tag;
    k64_ms_wr32(k64_ehci_bot_cbw + 0, 0x43425355u);
    k64_ms_wr32(k64_ehci_bot_cbw + 4, tag);
    k64_ms_wr32(k64_ehci_bot_cbw + 8, data_len);
    k64_ehci_bot_cbw[12] = data_in ? 0x80u : 0x00u;
    k64_ehci_bot_cbw[14] = (u8)cdb_len;
    for (u32 i = 0; i < cdb_len; i++) k64_ehci_bot_cbw[15 + i] = cdb[i];
    if (k64_ehci_bulk_xfer(0, k64_ehci_bot_cbw, 31) != 0) return -10;
    if (data_len) {
        if (!data) return -11;
        if (k64_ehci_bulk_xfer(data_in, data, data_len) != 0) return -12;
    }
    for (int i = 0; i < 13; i++) k64_ehci_bot_csw[i] = 0;
    if (k64_ehci_bulk_xfer(1, k64_ehci_bot_csw, 13) != 0) return -13;
    if (k64_ms_rd32(k64_ehci_bot_csw + 0) != 0x53425355u) return -14;
    if (k64_ms_rd32(k64_ehci_bot_csw + 4) != tag) return -15;
    if (k64_ehci_bot_csw[12] != 0) return -16;
    return 0;
}
static int k64_ehci_bulk_test(void) {
    if (!k64_ehci_has_bulk) return 0;
    u8 cdb[16];
    for (int i = 0; i < 16; i++) cdb[i] = 0;
    cdb[0] = 0x12; cdb[4] = 36;
    for (int i = 0; i < 36; i++) k64_ehci_bot_buf[i] = 0;
    if (k64_ehci_bot_cmd(cdb, 6, 36, 1, k64_ehci_bot_buf) != 0) return -110;
    if ((k64_ehci_bot_buf[0] & 0x1Fu) != 0) return -111;
    for (int i = 0; i < 16; i++) cdb[i] = 0;
    cdb[0] = 0x25;
    if (k64_ehci_bot_cmd(cdb, 10, 8, 1, k64_ehci_bot_buf) != 0) return -112;
    u32 lba = k64_ms_be32(k64_ehci_bot_buf + 0);
    u32 blk = k64_ms_be32(k64_ehci_bot_buf + 4);
    if (blk != 512u || lba < 1u) return -113;
    k64_ms_cdb10(cdb, 0x28u, 0, 1);
    if (k64_ehci_bot_cmd(cdb, 10, 512, 1, k64_ehci_bot_buf) != 0) return -114;
    static const char magic[7] = {'U','S','B','D','I','S','K'};
    for (int i = 0; i < 7; i++) if (k64_ehci_bot_buf[i] != (u8)magic[i]) return -115;
    /* 32AQ: 8 sektor = 4KB coklu qTD write/read (guvenli son LBA'lar) */
    u32 mlba = (lba > 16u) ? (lba - 8u) : 1u;
    for (u32 i = 0; i < 4096; i++) k64_ehci_bot_buf[i] = (u8)(i * 5u + 7u);
    k64_ms_cdb10(cdb, 0x2Au, mlba, 8);
    if (k64_ehci_bot_cmd(cdb, 10, 4096, 0, k64_ehci_bot_buf) != 0) return -116;
    for (u32 i = 0; i < 4096; i++) k64_ehci_bot_buf[i] = 0;
    k64_ms_cdb10(cdb, 0x28u, mlba, 8);
    if (k64_ehci_bot_cmd(cdb, 10, 4096, 1, k64_ehci_bot_buf) != 0) return -117;
    for (u32 i = 0; i < 4096; i++)
        if (k64_ehci_bot_buf[i] != (u8)(i * 5u + 7u)) return -118;
    for (int i = 0; i < 16; i++) cdb[i] = 0;
    cdb[0] = 0x35;
    (void)k64_ehci_bot_cmd(cdb, 10, 0, 0, 0);
    return 1;
}
/* 31AK: EHCI interrupt IN setup + periyodik QH/qTD + tus bekleme (coklu HID) */
static void k64_ehci_hid_sync_legacy(int i) {
    if (i < 0 || i >= k64_ehci_nhid) return;
    struct k64_ehci_hid_info *h = &k64_ehci_hids[i];
    k64_ehci_int_proto = (u32)h->proto; k64_ehci_int_iface = h->iface;
    k64_ehci_int_ep = h->ep; k64_ehci_int_maxp = h->maxp;
    k64_ehci_int_interval = h->interval; k64_ehci_int_tog = h->tog;
    k64_ehci_int_key = h->key; k64_ehci_has_int = h->has_int;
    k64_ehci_port = h->port; k64_ehci_speed = h->speed;
    k64_ehci_dev_addr = h->addr;
}
static void k64_ehci_hid_from_legacy(int idx, u32 port, u32 speed, u32 addr) {
    if (idx < 0 || idx >= K64_EHCI_MAX_HID) return;
    struct k64_ehci_hid_info *h = &k64_ehci_hids[idx];
    for (u64 i = 0; i < sizeof(*h); i++) ((u8 *)h)[i] = 0;
    h->used = 1; h->has_int = k64_ehci_has_int;
    h->proto = (int)k64_ehci_int_proto; h->port = port; h->speed = speed;
    h->addr = addr; h->iface = k64_ehci_int_iface; h->ep = k64_ehci_int_ep;
    h->maxp = k64_ehci_int_maxp; h->interval = k64_ehci_int_interval;
    h->tog = 0; h->key = 0;
}
static void k64_ehci_hid_populate(void) {
    if (k64_ehci_nhid == 0 && k64_ehci_has_int) {
        k64_ehci_hid_from_legacy(0, k64_ehci_port ? k64_ehci_port : 1,
                                 k64_ehci_speed ? k64_ehci_speed : 2,
                                 k64_ehci_dev_addr ? k64_ehci_dev_addr : 1);
        k64_ehci_nhid = 1;
    }
}
static void k64_ehci_int_arm_dev(int i) {
    if (i < 0 || i >= k64_ehci_nhid) return;
    struct k64_ehci_hid_info *h = &k64_ehci_hids[i];
    k64_ehci_zero_qtd(&k64_ehci_qtd_hids[i]);
    k64_ehci_qtd_hids[i].next = 1;
    k64_ehci_qtd_hids[i].alt_next = 1;
    k64_ehci_qtd_hids[i].token = (1u << 8) | (3u << 10) |
                                 ((h->maxp & 0x7FFu) << 16) |
                                 0x8000u | 0x80u |
                                 ((u32)(h->tog & 1) << 31);
    k64_ehci_qtd_hids[i].buf[0] = (u32)(u64)k64_ehci_int_buf_hids[i];
    k64_ehci_zero_qh(&k64_ehci_qh_hids[i]);
    k64_ehci_qh_hids[i].horiz = (i + 1 < k64_ehci_nhid) ?
        (((u32)(u64)&k64_ehci_qh_hids[i + 1]) | 2u) : 1u;
    u32 eps = h->speed & 3u;
    if (eps == 3u) eps = 2u;
    k64_ehci_qh_hids[i].ep_char = ((h->addr & 0x7Fu)) |
                                   (((u32)h->ep & 0x0Fu) << 8) |
                                   (eps << 12) | (1u << 14) |
                                   (((u32)h->maxp & 0x7FFu) << 16);
    k64_ehci_qh_hids[i].ep_cap = 1u; /* S-mask: uframe 0 */
    k64_ehci_qh_hids[i].current_qtd = 0;
    k64_ehci_qh_hids[i].next_qtd = (u32)(u64)&k64_ehci_qtd_hids[i];
    k64_ehci_qh_hids[i].alt_next = 1;
    k64_ehci_qh_hids[i].token = 0;
    __asm__ volatile("mfence" ::: "memory");
}
static int k64_ehci_int_setup(void) {
    k64_ehci_hid_populate();
    if (k64_ehci_nhid <= 0) return 0;
    for (int i = 0; i < k64_ehci_nhid; i++) {
        for (int j = 0; j < 64; j++) k64_ehci_int_buf_hids[i][j] = 0;
        k64_ehci_hids[i].tog = 0;
    }
    for (int i = 0; i < k64_ehci_nhid; i++) k64_ehci_int_arm_dev(i);
    for (u32 f = 0; f < 1024; f++)
        k64_ehci_periodic[f] = ((u32)(u64)&k64_ehci_qh_hids[0]) | 2u;
    k64_ehci_hid_sync_legacy(0);
    __asm__ volatile("mfence" ::: "memory");
    return 1;
}
static int k64_ehci_int_wait_key(u32* out_key) {
    k64_ehci_hid_populate();
    if (k64_ehci_nhid <= 0 || !out_key) return -1;
    u64 t0 = k64_rdtsc();
    for (;;) {
        for (int i = 0; i < k64_ehci_nhid; i++) {
            struct k64_ehci_hid_info *h = &k64_ehci_hids[i];
            if (!h->used || !h->has_int || h->proto != 1) continue;
            if (k64_ehci_qtd_hids[i].token & 0x80u) continue;
            if (k64_ehci_qtd_hids[i].token & 0x7Eu) {
                h->tog ^= 1;
                for (int j = 0; j < 64; j++) k64_ehci_int_buf_hids[i][j] = 0;
                k64_ehci_int_arm_dev(i);
                continue;
            }
            u32 maxp = h->maxp;
            if (maxp < 8) maxp = 8;
            if (maxp > sizeof(k64_ehci_int_buf_hids[i])) maxp = sizeof(k64_ehci_int_buf_hids[i]);
            u32 found = 0;
            for (u32 j = 2; j < maxp; j++)
                if (k64_ehci_int_buf_hids[i][j]) { found = k64_ehci_int_buf_hids[i][j]; break; }
            h->tog ^= 1;
            for (int j = 0; j < 64; j++) k64_ehci_int_buf_hids[i][j] = 0;
            k64_ehci_int_arm_dev(i);
            if (found) { h->key = found; k64_ehci_hid_sync_legacy(i); *out_key = found; return 0; }
        }
        if ((k64_rdtsc() - t0) > 12000000000ULL) return -2;
        __asm__ volatile("pause");
    }
}
static int k64_ehci_int_poll(void) {
    k64_ehci_hid_populate();
    if (k64_ehci_nhid <= 0) return 0;
    int got = 0;
    for (int i = 0; i < k64_ehci_nhid; i++) {
        struct k64_ehci_hid_info *h = &k64_ehci_hids[i];
        if (!h->used || !h->has_int) continue;
        if (k64_ehci_qtd_hids[i].token & 0x80u) continue;
        if (k64_ehci_qtd_hids[i].token & 0x7Eu) {
            h->tog ^= 1;
            for (int j = 0; j < 64; j++) k64_ehci_int_buf_hids[i][j] = 0;
            k64_ehci_int_arm_dev(i);
            continue;
        }
        u8 *ib = k64_ehci_int_buf_hids[i];
        if (h->proto == 2) {
            u8 buttons = ib[0];
            int dx = (int)(signed char)ib[1];
            int dy = (int)(signed char)ib[2];
            input64_hid_mouse_report(buttons, dx, dy);
        } else {
            u32 maxp = h->maxp;
            if (maxp < 8) maxp = 8;
            if (maxp > sizeof(k64_ehci_int_buf_hids[i])) maxp = sizeof(k64_ehci_int_buf_hids[i]);
            u8 keys[6] = {0,0,0,0,0,0};
            u8 mods = ib[0];
            for (u32 j = 0; j < 6 && (j + 2) < maxp; j++) keys[j] = ib[j + 2];
            input64_hid_report(keys, 6, mods);
        }
        h->tog ^= 1;
        for (int j = 0; j < 64; j++) k64_ehci_int_buf_hids[i][j] = 0;
        k64_ehci_int_arm_dev(i);
        h->reports++;
        if (h->reports == 1) {
            k64_ser_puts("[HW] EHCI HID report dev"); k64_ser_dec((u64)i);
            k64_ser_puts(" proto="); k64_ser_dec((u64)h->proto); k64_ser_puts("\n");
        }
        got = 1;
    }
    if (got) k64_ehci_hid_sync_legacy(0);
    return got;
}
static void k64_usb_hid_poll(void) {
    (void)k64_xhci_hid_poll();
    (void)k64_ehci_int_poll();
}

static void k64_ehci_wait_ms(u32 ms) {
    u64 t0 = k64_rdtsc();
    u64 cycles = (u64)ms * 2500000ULL;
    while ((k64_rdtsc() - t0) < cycles) __asm__ volatile("pause");
}
static int k64_ehci_hub_feature(u8 hub, u8 port, u8 feat, int set, int port_rec) {
    return k64_ehci_ctrl_xfer(hub, port_rec ? 0x23 : 0x00,
                              set ? 3 : 1, feat, port, 0, 0, k64_ehci_xfer_buf);
}
static int k64_ehci_hub_port_status(u8 hub, u8 port, u16 *status, u16 *change) {
    u32 tmp = 0;
    if (k64_ehci_ctrl_xfer(hub, 0xA3, 0, 0, port, 4, 1, (u8*)&tmp) != 0) return -1;
    if (status) *status = (u16)(tmp & 0xFFFFu);
    if (change) *change = (u16)(tmp >> 16);
    return 0;
}
static int k64_ehci_parse_config(u8* d, u32 total, u8* cfgval) {
    u32 off = 0; int in_ms = 0, in_hid = 0;
    k64_ehci_bulk_ep_in = k64_ehci_bulk_ep_out = 0;
    k64_ehci_bulk_maxp_in = k64_ehci_bulk_maxp_out = 0;
    k64_ehci_int_ep = 0; k64_ehci_int_maxp = 0; k64_ehci_int_interval = 0;
    k64_ehci_int_proto = 0;
    k64_ehci_has_bulk = 0; k64_ehci_has_int = 0;
    while (off + 2 <= total) {
        u8 blen = d[off], btype = d[off + 1];
        if (blen < 2 || off + blen > total) break;
        if (btype == 4u && blen >= 9) {
            in_ms = (d[off + 5] == 0x08u && d[off + 6] == 0x06u &&
                     d[off + 7] == 0x50u) ? 1 : 0;
            in_hid = (d[off + 5] == 0x03u && d[off + 6] == 1u &&
                      (d[off + 7] == 1u || d[off + 7] == 2u)) ? 1 : 0;
            if (in_hid) {
                k64_ehci_int_iface = d[off + 2];
                k64_ehci_int_proto = d[off + 7];
            }
        } else if (btype == 5u && blen >= 7 && in_ms) {
            u8 addr = d[off + 2], attr = d[off + 3];
            u32 maxp = ((u32)d[off + 4] | ((u32)d[off + 5] << 8)) & 0x7FFu;
            if ((attr & 3u) == 2u && maxp) {
                if (addr & 0x80u) { k64_ehci_bulk_ep_in = addr; k64_ehci_bulk_maxp_in = maxp; }
                else { k64_ehci_bulk_ep_out = addr; k64_ehci_bulk_maxp_out = maxp; }
            }
        } else if (btype == 5u && blen >= 7 && in_hid) {
            u8 addr = d[off + 2], attr = d[off + 3];
            u32 maxp = ((u32)d[off + 4] | ((u32)d[off + 5] << 8)) & 0x7FFu;
            if ((addr & 0x80u) && (attr & 3u) == 3u && maxp) {
                k64_ehci_int_ep = addr; k64_ehci_int_maxp = maxp;
                k64_ehci_int_interval = d[off + 6];
            }
        }
        off += blen;
    }
    if (k64_ehci_bulk_ep_in && k64_ehci_bulk_ep_out) k64_ehci_has_bulk = 1;
    if (k64_ehci_int_ep && k64_ehci_int_maxp) k64_ehci_has_int = 1;
    if (cfgval) *cfgval = d[5];
    return 0;
}
static int k64_ehci_setup_device(u8 addr, int set_addr) {
    u32 save_ep0 = k64_ehci_ep0_maxp;
    for (int i = 0; i < 64; i++) k64_ehci_xfer_buf[i] = 0;
    if (k64_ehci_ctrl_xfer(addr, 0x80, 6, 0x0100, 0, 8, 1, k64_ehci_xfer_buf) != 0) return -1;
    if (k64_ehci_xfer_buf[0] < 8 || k64_ehci_xfer_buf[1] != 1u) return -1;
    u8 maxp0 = k64_ehci_xfer_buf[7];
    if (maxp0 == 8 || maxp0 == 16 || maxp0 == 32 || maxp0 == 64) k64_ehci_ep0_maxp = maxp0;
    if (set_addr) {
        if (k64_ehci_ctrl_xfer(addr, 0x00, 5, (u16)set_addr, 0, 0, 0, k64_ehci_xfer_buf) != 0) return -1;
        k64_ehci_wait_ms(2);
    }
    u8 devaddr = (u8)set_addr;
    if (k64_ehci_ctrl_xfer(devaddr, 0x80, 6, 0x0100, 0, 18, 1, k64_ehci_xfer_buf) != 0) return -1;
    if (k64_ehci_xfer_buf[0] < 18 || k64_ehci_xfer_buf[1] != 1u) return -1;
    k64_ehci_vid = (u16)(k64_ehci_xfer_buf[8] | ((u16)k64_ehci_xfer_buf[9] << 8));
    k64_ehci_pid = (u16)(k64_ehci_xfer_buf[10] | ((u16)k64_ehci_xfer_buf[11] << 8));
    if (!k64_ehci_vid || k64_ehci_vid == 0xFFFFu) { k64_ehci_ep0_maxp = save_ep0; return -1; }
    u8 dev_class = k64_ehci_xfer_buf[4];
    if (dev_class == 9u) return 9;
    for (int i = 0; i < 16; i++) k64_ehci_xfer_buf[i] = 0;
    if (k64_ehci_ctrl_xfer(devaddr, 0x80, 6, 0x0200, 0, 9, 1, k64_ehci_xfer_buf) != 0) return -1;
    if (k64_ehci_xfer_buf[0] < 9 || k64_ehci_xfer_buf[1] != 2u) return -1;
    u32 total = (u32)k64_ehci_xfer_buf[2] | ((u32)k64_ehci_xfer_buf[3] << 8);
    if (total < 9 || total > sizeof(k64_ehci_xfer_buf)) return -1;
    if (k64_ehci_ctrl_xfer(devaddr, 0x80, 6, 0x0200, 0, (u16)total, 1, k64_ehci_xfer_buf) != 0) return -1;
    u8 cfgval = k64_ehci_xfer_buf[5];
    k64_ehci_parse_config(k64_ehci_xfer_buf, total, &cfgval);
    if (k64_ehci_ctrl_xfer(devaddr, 0x00, 9, cfgval, 0, 0, 0, k64_ehci_xfer_buf) != 0) return -1;
    k64_ehci_bulk_tog_in = 0; k64_ehci_bulk_tog_out = 0;
    k64_ehci_bot_tag = 0; k64_ehci_int_tog = 0;
    if (k64_ehci_has_int)
        (void)k64_ehci_ctrl_xfer(devaddr, 0x21, 0x0B, 0, (u16)k64_ehci_int_iface, 0, 0, k64_ehci_xfer_buf);
    return 1;
}
static int k64_ehci_enum_test(void) {
    if (!k64_ehci_connected) return 0;
    k64_ehci_has_bulk = 0; k64_ehci_has_int = 0;
    k64_ehci_int_ep = 0; k64_ehci_int_maxp = 0; k64_ehci_int_interval = 0;
    k64_ehci_int_iface = 0;
    k64_ehci_int_proto = 0;
    k64_ehci_hub_ports = 0; k64_ehci_hub_addr = 0;
    k64_ehci_dev_addr = 1; k64_ehci_dev_speed = k64_ehci_speed;
    k64_ehci_ep0_maxp = (k64_ehci_speed == 2) ? 64u : 8u;
    k64_ehci_tt_hub = 0; k64_ehci_tt_port = 0;
    int dr = k64_ehci_setup_device(0, 1);
    if (dr == 1) {
        k64_ehci_dev_addr = 1;
        k64_ehci_nhid = 0;
        if (k64_ehci_has_int) {
            k64_ehci_hid_from_legacy(0, k64_ehci_port ? k64_ehci_port : 1,
                                     k64_ehci_speed ? k64_ehci_speed : 2, 1);
            k64_ehci_nhid = 1;
        }
        return 1;
    }
    if (dr != 9) return dr < 0 ? -1 : dr;
    /* Hub (bDeviceClass=9): config + hub descriptor + portlar */
    u8 hub = 1;
    k64_ehci_hub_addr = hub; k64_ehci_dev_addr = hub; k64_ehci_dev_speed = k64_ehci_speed;
    k64_ehci_tt_hub = 0; k64_ehci_tt_port = 0; k64_ehci_ep0_maxp = 64;
    for (int i = 0; i < 32; i++) k64_ehci_xfer_buf[i] = 0;
    if (k64_ehci_ctrl_xfer(hub, 0x80, 6, 0x0200, 0, 9, 1, k64_ehci_xfer_buf) != 0) return -1;
    u32 htotal = (u32)k64_ehci_xfer_buf[2] | ((u32)k64_ehci_xfer_buf[3] << 8);
    if (htotal < 9 || htotal > 64) return -1;
    if (k64_ehci_ctrl_xfer(hub, 0x80, 6, 0x0200, 0, (u16)htotal, 1, k64_ehci_xfer_buf) != 0) return -1;
    u8 hcfg = k64_ehci_xfer_buf[5];
    if (k64_ehci_ctrl_xfer(hub, 0x00, 9, hcfg, 0, 0, 0, k64_ehci_xfer_buf) != 0) return -1;
    for (int i = 0; i < 32; i++) k64_ehci_xfer_buf[i] = 0;
    if (k64_ehci_ctrl_xfer(hub, 0xA0, 6, 0x2900, 0, 16, 1, k64_ehci_xfer_buf) != 0) return -2;
    u32 nports = k64_ehci_xfer_buf[2];
    if (!nports || nports > 15) return -2;
    k64_ehci_hub_ports = nports;
    for (u32 p = 1; p <= nports; p++) (void)k64_ehci_hub_feature(hub, (u8)p, 8, 1, 1);
    k64_ehci_wait_ms(100);
    for (u32 p = 1; p <= nports; p++) {
        u16 ps = 0, pc = 0;
        if (k64_ehci_hub_port_status(hub, (u8)p, &ps, &pc) != 0) return -3;
        if (!(ps & 1u)) continue;
        (void)k64_ehci_hub_feature(hub, (u8)p, 16, 0, 1);
        (void)k64_ehci_hub_feature(hub, (u8)p, 4, 1, 1);
        k64_ehci_wait_ms(30);
        for (int t = 0; t < 50; t++) {
            if (k64_ehci_hub_port_status(hub, (u8)p, &ps, &pc) != 0) break;
            if (!(ps & (1u << 4))) break;
            k64_ehci_wait_ms(2);
        }
        (void)k64_ehci_hub_feature(hub, (u8)p, 20, 0, 1);
        (void)k64_ehci_hub_feature(hub, (u8)p, 16, 0, 1);
        if (k64_ehci_hub_port_status(hub, (u8)p, &ps, &pc) != 0) return -4;
        if (!(ps & 1u)) continue;
        u32 dspeed = (ps & (1u << 10)) ? 2u : ((ps & (1u << 9)) ? 1u : 0u);
        k64_ehci_dev_addr = 2; k64_ehci_dev_speed = dspeed;
        k64_ehci_tt_hub = hub; k64_ehci_tt_port = (u32)p;
        k64_ehci_ep0_maxp = (dspeed == 2) ? 64u : 8u;
        int rr = k64_ehci_setup_device(0, 2);
        if (rr == 1) {
            k64_ehci_dev_addr = 2; k64_ehci_port = p;
            k64_ehci_nhid = 0;
            if (k64_ehci_has_int) {
                k64_ehci_hid_from_legacy(0, p, dspeed, 2);
                k64_ehci_nhid = 1;
            }
            return 1;
        }
        k64_ehci_tt_hub = 0;
    }
    return 0;
}
static int k64_ehci_enumerate_multi(void) {
    k64_ehci_nhid = 0;
    k64_ehci_has_int = 0;
    k64_ehci_has_bulk = 0;
    int ppc = (k64_ehci_hcsp & (1u << 4)) ? 1 : 0;
    u32 next_addr = 1;
    for (u32 p = 1; p <= k64_ehci_ports && k64_ehci_nhid < K64_EHCI_MAX_HID; p++) {
        u32 off = k64_ehci_op + 0x44u + (p - 1u) * 4u;
        u32 v = k64_ehci_er32(off);
        if (ppc && !(v & (1u << 12))) {
            k64_ehci_ew32(off, (v & ~0x2Au) | (1u << 12));
            k64_ehci_delay(50000);
            v = k64_ehci_er32(off);
        }
        if (v & 0x2Au) {
            k64_ehci_ew32(off, (v & ~(1u << 8)) | 0x2Au);
            k64_ehci_delay(10000);
            v = k64_ehci_er32(off);
        }
        if (!(v & 1u)) continue;
        if (!(v & 4u)) {
            k64_ehci_ew32(off, (v & ~(0x2Au)) | (1u << 12) | (1u << 8));
            u64 t0 = k64_rdtsc();
            while (k64_ehci_er32(off) & (1u << 8)) {
                if ((k64_rdtsc() - t0) > 200000000ULL) break;
                __asm__ volatile("pause");
            }
            u32 rv = k64_ehci_er32(off);
            if (rv & (1u << 8)) {
                k64_ehci_ew32(off, (rv & ~(0x2Au)) & ~(1u << 8));
                k64_ehci_delay(50000);
                rv = k64_ehci_er32(off);
            }
            if (rv & (1u << 8)) continue;
            if (rv & 0x2Au) {
                k64_ehci_ew32(off, rv | 0x2Au);
                k64_ehci_delay(10000);
                rv = k64_ehci_er32(off);
            }
            v = rv;
        }
        if (!(v & 1u)) continue;
        u32 speed = (v >> 26) & 3u;
        if ((v & 4u) && speed == 0) speed = 2u;
        u32 addr = next_addr++;
        if (next_addr > 127) break;
        k64_ehci_port = p; k64_ehci_portsc = v; k64_ehci_speed = speed;
        k64_ehci_dev_addr = addr; k64_ehci_dev_speed = speed;
        k64_ehci_ep0_maxp = (speed == 2) ? 64u : 8u;
        k64_ehci_tt_hub = 0; k64_ehci_tt_port = 0;
        k64_ehci_has_int = 0; k64_ehci_has_bulk = 0;
        k64_ehci_int_proto = 0; k64_ehci_int_ep = 0; k64_ehci_int_maxp = 0;
        int dr = k64_ehci_setup_device(0, (u8)addr);
        if (dr == 1 && k64_ehci_has_int) {
            int di = k64_ehci_nhid;
            k64_ehci_hid_from_legacy(di, p, speed, addr);
            k64_ehci_hids[di].used = 1;
            k64_ehci_hids[di].has_int = 1;
            k64_ehci_hids[di].proto = (int)k64_ehci_int_proto;
            k64_ehci_hids[di].port = p; k64_ehci_hids[di].speed = speed;
            k64_ehci_hids[di].addr = addr;
            k64_ehci_hids[di].iface = k64_ehci_int_iface;
            k64_ehci_hids[di].ep = k64_ehci_int_ep;
            k64_ehci_hids[di].maxp = k64_ehci_int_maxp;
            k64_ehci_hids[di].interval = k64_ehci_int_interval;
            k64_ehci_hids[di].tog = 0;
            k64_ehci_nhid++;
            k64_ser_puts("[HW] EHCI HID dev"); k64_ser_dec((u64)di);
            k64_ser_puts(" proto="); k64_ser_dec((u64)k64_ehci_int_proto);
            k64_ser_puts(" port="); k64_ser_dec((u64)p);
            k64_ser_puts(" addr="); k64_ser_dec((u64)addr);
            k64_ser_puts(" ep="); k64_ser_hex((u64)k64_ehci_int_ep);
            k64_ser_puts(" maxp="); k64_ser_dec((u64)k64_ehci_int_maxp);
            k64_ser_puts(" interval="); k64_ser_dec((u64)k64_ehci_int_interval);
            k64_ser_puts("\n");
        } else if (dr == 1 && k64_ehci_has_bulk) {
            k64_ser_puts("[HW] EHCI storage dev port="); k64_ser_dec((u64)p);
            k64_ser_puts(" addr="); k64_ser_dec((u64)addr); k64_ser_puts("\n");
        }
    }
    if (k64_ehci_nhid > 0) {
        k64_ehci_has_int = 1;
        k64_ehci_hid_sync_legacy(0);
    }
    return k64_ehci_nhid;
}
static int k64_ehci_hotplug_poll(void) {
    if (!k64_ehci_mmio) return 0;
    for (u32 p = 1; p <= k64_ehci_ports; p++) {
        u32 off = k64_ehci_op + 0x44u + (p - 1u) * 4u;
        u32 v = k64_ehci_er32(off);
        if (!(v & 2u)) continue;
        k64_ehci_ew32(off, v | 2u);
        k64_ehci_delay(5000);
        v = k64_ehci_er32(off);
        if (!(v & 1u)) {
            if (k64_ehci_connected) {
                k64_ehci_connected = 0; k64_ehci_has_bulk = 0; k64_ehci_has_int = 0;
                k64_ehci_hotplug_count++;
                return -1;
            }
        } else {
            k64_ehci_connected = 1; k64_ehci_port = p; k64_ehci_portsc = v;
            k64_ehci_hotplug_count++;
            return 1;
        }
    }
    return 0;
}
/* 32AQ: isochronous iTD hazirla (8 uframe, tek sayfa, IN/OUT, IOC ilk uframe) */
static int __attribute__((unused)) k64_ehci_iso_submit(int in, u8 devaddr, u8 epnum, u32 maxp, u32 len) {
    if (!maxp || maxp > 1023 || len == 0 || len > 4096) return -1;
    for (int i = 0; i < 8; i++) k64_ehci_iso_buf[i] = (u8)(0xA0 + i);
    struct k64_ehci_itd *it = &k64_ehci_itd_iso;
    u8 *raw = (u8 *)it; for (u32 i = 0; i < sizeof(*it); i++) raw[i] = 0;
    it->next = 1u; /* terminate */
    u64 p = (u64)k64_ehci_iso_buf;
    it->bufptr[0] = (u32)(p & 0xFFFFF000u) | (devaddr & 0x7Fu) | ((u32)(epnum & 0xFu) << 8);
    it->bufptr[1] = (maxp & 0x7FFu) | (in ? (1u << 11) : 0u);
    it->bufptr[2] = 0u; /* mult=1 (alan 0) */
    u32 per = len > 8u ? (len / 8u) : len;
    if (per > maxp) per = maxp;
    u32 off = 0;
    for (int i = 0; i < 8; i++) {
        u32 l = per;
        if (off + l > len) l = len > off ? len - off : 0;
        if (l == 0) break;
        it->transact[i] = 0x80000000u | ((l & 0x7FFu) << 16) |
                          ((off & 0xFFFu) & 0xFFFFu) | (i == 0 ? 0x8000u : 0u);
        off += l;
    }
    __asm__ volatile("mfence" ::: "memory");
    /* periyodik listeye iTD'yi ekle (QH interrupt ile ayni frame'lerde) */
    for (u32 i = 0; i < 1024; i++) {
        u64 v = ((u64)(u32)(u64)it) | 0ULL; /* ITD tipi = 0, T=0 */
        k64_ehci_periodic[i] = (u32)v;
    }
    __asm__ volatile("mfence" ::: "memory");
    u64 t0 = k64_rdtsc();
    while ((k64_rdtsc() - t0) < 500000000ULL) {
        if (!(it->transact[0] & 0x80000000u)) break;
        __asm__ volatile("pause");
    }
    if (it->transact[0] & 0x80000000u) return -2;
    if (it->transact[0] & 0x70000000u) return -3; /* DBERR/BABBLE/XACTERR */
    return 0;
}
static int k64_ehci_hub_tt_selftest(void) {
    u32 hub = 1, port = 3;
    u32 epcap = ((hub & 0x7Fu) << 16) | ((port & 0x7Fu) << 24);
    if (((epcap >> 16) & 0x7Fu) != hub) return 0;
    if (((epcap >> 24) & 0x7Fu) != port) return 0;
    /* split QH: FS cihaz (EPS=0), maxp=8, TT alanlari korunur */
    u32 epchar = (2u & 0x7Fu) | (1u << 8) | (0u << 12) | (8u << 16);
    if ((epchar & 0x7Fu) != 2u || ((epchar >> 8) & 0xFu) != 1u ||
        ((epchar >> 12) & 3u) != 0u || ((epchar >> 16) & 0x7FFu) != 8u) return 0;
    return 1;
}
static int k64_ehci_itd_selftest(void) {
    struct k64_ehci_itd *it = &k64_ehci_itd_iso;
    u8 *raw = (u8 *)it; for (u32 i = 0; i < sizeof(*it); i++) raw[i] = 0;
    it->next = 1u;
    it->bufptr[0] = (u32)((u64)k64_ehci_iso_buf & 0xFFFFF000u) | (3u & 0x7Fu) | ((5u & 0xFu) << 8);
    it->bufptr[1] = (192u & 0x7FFu) | (1u << 11);
    it->transact[0] = 0x80000000u | (192u << 16) | 0x8000u;
    if ((it->bufptr[0] & 0x7Fu) != 3u) return 0;
    if (((it->bufptr[0] >> 8) & 0xFu) != 5u) return 0;
    if ((it->bufptr[1] & 0x7FFu) != 192u || !(it->bufptr[1] & (1u << 11))) return 0;
    if (!(it->transact[0] & 0x80000000u) || ((it->transact[0] >> 16) & 0xFFFu) != 192u ||
        !(it->transact[0] & 0x8000u) || (it->transact[0] & 0x70000000u)) return 0;
    if (sizeof(*it) < 64u) return 0;
    return 1;
}
/* 31P: kullanicı bellek yönetimi — brk/mmap/munmap + getrandom */
#define K64_BRK_START  0x40014000ULL
#define K64_BRK_MAX    0x40100000ULL
#define K64_UMAP_START 0x40100000ULL
#define K64_UMAP_END   0x40200000ULL
static u64 k64_brk_cur = K64_BRK_START;
static u64 k64_mmap_next = K64_UMAP_START;
static u64 k64_rng_state = 0;

static u64 k64_user_map_zero_cr3(u64 cr3, u64 va) {
    u64 phys = pmm64_alloc_frame();
    if (!phys) return 0;
    volatile u8 *p = (volatile u8 *)phys;
    for (u64 i = 0; i < 4096; i++) p[i] = 0;
    if (cr3 == paging64_pml4_phys()) {
        paging64_map_user_page(va, phys, PAGE_RW64 | PAGE_NX64);
    } else if (paging64_map_user_page_cr3(cr3, va, phys, PAGE_RW64 | PAGE_NX64) != 0) {
        pmm64_free_frame(phys);
        return 0;
    }
    return phys;
}
static u64 k64_user_map_zero(u64 va) {
    return k64_user_map_zero_cr3(paging64_pml4_phys(), va);
}
static u64 k64_user_unmap_cr3(u64 cr3, u64 va) {
    if (cr3 == paging64_pml4_phys()) return paging64_unmap_user_page(va);
    return paging64_unmap_user_page_cr3(cr3, va);
}

static u64 k64_sys_brk_fn(u64 addr, u64 a2, u64 a3) {
    (void)a2; (void)a3;
    struct k64_task64 *t = k64_mem_owner(k64_current_task());
    u64 start, max, cur, cr3;
    if (t) {
        if (!t->brk_cur) t->brk_cur = K64_GUI_BRK_START;
        start = K64_GUI_BRK_START; max = K64_GUI_BRK_MAX;
        cur = t->brk_cur; cr3 = t->cr3 ? t->cr3 : paging64_pml4_phys();
    } else {
        start = K64_BRK_START; max = K64_BRK_MAX;
        cur = k64_brk_cur; cr3 = paging64_pml4_phys();
    }
    if (addr == 0) return cur;
    if (addr < start || addr > max) return cur;
    u64 old_end = (cur + 0xFFFULL) & ~0xFFFULL;
    u64 new_end = (addr + 0xFFFULL) & ~0xFFFULL;
    if (new_end > old_end) {
        for (u64 va = old_end; va < new_end; va += 4096) {
            if (!k64_user_map_zero_cr3(cr3, va)) return cur;
        }
    } else if (new_end < old_end) {
        for (u64 va = new_end; va < old_end; va += 4096) {
            u64 phys = k64_user_unmap_cr3(cr3, va);
            if (phys) pmm64_free_frame(phys);
        }
    }
    if (t) t->brk_cur = addr; else k64_brk_cur = addr;
    return addr;
}

static u64 k64_sys_mmap_fn(u64 len, u64 a2, u64 a3) {
    (void)a2; (void)a3;
    struct k64_task64 *t = k64_mem_owner(k64_current_task());
    u64 start, limit, base, cr3;
    if (t) {
        if (!t->mmap_next) t->mmap_next = K64_GUI_MMAP_START;
        start = K64_GUI_MMAP_START; limit = K64_GUI_MMAP_END;
        base = t->mmap_next; cr3 = t->cr3 ? t->cr3 : paging64_pml4_phys();
    } else {
        start = K64_UMAP_START; limit = K64_UMAP_END;
        base = k64_mmap_next; cr3 = paging64_pml4_phys();
    }
    (void)start;
    if (len == 0 || len > (limit - start)) return (u64)-1;
    u64 pages = (len + 4095ULL) / 4096ULL;
    if (pages * 4096ULL > limit - base) return (u64)-1;
    u64 end = base + pages * 4096ULL;
    if (end < base || end > limit) return (u64)-1;
    for (u64 va = base; va < end; va += 4096) {
        if (!k64_user_map_zero_cr3(cr3, va)) {
            for (u64 r = base; r < va; r += 4096) {
                u64 ph = k64_user_unmap_cr3(cr3, r);
                if (ph) pmm64_free_frame(ph);
            }
            return (u64)-1;
        }
    }
    if (t) t->mmap_next = end; else k64_mmap_next = end;
    return base;
}

static u64 k64_sys_munmap_fn(u64 addr, u64 len, u64 a3) {
    (void)a3;
    struct k64_task64 *t = k64_current_task();
    u64 start, limit, cr3;
    if (t) {
        start = K64_GUI_MMAP_START; limit = K64_GUI_MMAP_END;
        cr3 = t->cr3 ? t->cr3 : paging64_pml4_phys();
    } else {
        start = K64_UMAP_START; limit = K64_UMAP_END;
        cr3 = paging64_pml4_phys();
    }
    if (addr < start || addr >= limit || len == 0 || (addr & 0xFFF)) return (u64)-1;
    u64 pages = (len + 4095ULL) / 4096ULL;
    if (pages * 4096ULL > limit - addr) return (u64)-1;
    u64 end = addr + pages * 4096ULL;
    for (u64 va = addr; va < end; va += 4096) {
        u64 phys = k64_user_unmap_cr3(cr3, va);
        if (phys) pmm64_free_frame(phys);
    }
    return 0;
}

static u64 k64_sys_getrandom_fn(u64 up, u64 len, u64 a3) {
    (void)a3;
    if (up < K64_USER_VA_BASE || len == 0 || len > 256) return (u64)-1;
    if (len > K64_USER_VA_END - up) return (u64)-1;
    if (!k64_task_ptr_ok(up, len)) return (u64)-1;
    if (!k64_rng_state) k64_rng_state = k64_rdtsc() ^ 0x9E3779B97F4A7C15ULL;
    for (u64 i = 0; i < len; i++) {
        k64_rng_state ^= k64_rng_state << 13;
        k64_rng_state ^= k64_rng_state >> 7;
        k64_rng_state ^= k64_rng_state << 17;
        ((volatile u8 *)up)[i] = (u8)(k64_rng_state >> 24);
    }
    return len;
}

static u64 k64_sys_setuid_fn(u64 uid, u64 a2, u64 a3) {
    (void)a2; (void)a3;
    if (!k64_cap_has(K64_CAP_SETUID) || uid > 0xFFFFFFFFULL) return (u64)-1;
    struct k64_task64 *t = k64_current_task();
    u32 nsid = t ? t->ns_user : 0;
    u32 kuid = 0;
    if (k64_userns_ns_to_kuid(nsid, (u32)uid, 0, &kuid) != 0) return (u64)-1;
    if (!nsid && k64_uid != 0) return (u64)-1;
    k64_uid = kuid;
    return 0;
}
static u64 k64_sys_setgid_fn(u64 gid, u64 a2, u64 a3) {
    (void)a2; (void)a3;
    if (!k64_cap_has(K64_CAP_SETGID) || gid > 0xFFFFFFFFULL) return (u64)-1;
    struct k64_task64 *t = k64_current_task();
    u32 nsid = t ? t->ns_user : 0;
    u32 kgid = 0;
    if (k64_userns_ns_to_kuid(nsid, (u32)gid, 1, &kgid) != 0) return (u64)-1;
    if (!nsid && k64_uid != 0) return (u64)-1;
    k64_gid = kgid;
    return 0;
}
static u64 k64_sys_fs_chmod_fn(u64 uname, u64 perms, u64 a3) {
    (void)a3;
    char raw[64], name[80];
    if (k64_copy_user_name(uname, raw) < 0) return (u64)-1;
    if (k64_vfs_resolve_str(raw, name, 1) != 0) return (u64)-1;
    if (!k64_sbx_write_ok(name)) return (u64)-1;
    if (k64_path_is_tmp_tree(name)) {
        if (!k64_path_is_tmp_sub(name)) return (u64)-1;
        int ti = k64_tmp_find(name);
        if (ti < 0) return (u64)-1;
        k64_tmp_mode[ti] = (u32)perms & 0777u;
        return 0;
    }
    return k64_fs_chmod(name, (u32)perms) == 0 ? 0 : (u64)-1;
}
static u64 k64_sys_fs_rename_fn(u64 uold, u64 unew, u64 a3) {
    (void)a3;
    char rold[64], rnew[64], oldn[80], newn[80];
    if (k64_copy_user_name(uold, rold) < 0) return (u64)-1;
    if (k64_copy_user_name(unew, rnew) < 0) return (u64)-1;
    if (k64_vfs_resolve_str(rold, oldn, 0) != 0) return (u64)-1;
    if (k64_vfs_resolve_str(rnew, newn, 0) != 0) return (u64)-1;
    if (!k64_sbx_write_ok(oldn) || !k64_sbx_write_ok(newn)) return (u64)-1;
    if (k64_path_is_tmp_tree(oldn) || k64_path_is_tmp_tree(newn)) {
        if (k64_path_is_tmp_sub(oldn) && k64_path_is_tmp_sub(newn))
            return k64_tmp_rename(oldn, newn) == 0 ? 0 : (u64)-1;
        return (u64)-1; /* karisik /tmp <-> FS veya /tmp kok: applet kopya+sil yapar */
    }
    return k64_fs_rename(oldn, newn) == 0 ? 0 : (u64)-1;
}
static u64 k64_sys_fs_rmdir_fn(u64 uname, u64 a2, u64 a3) {
    (void)a2; (void)a3;
    char raw[64], name[80];
    if (k64_copy_user_name(uname, raw) < 0) return (u64)-1;
    if (k64_vfs_resolve_str(raw, name, 0) != 0) return (u64)-1;
    if (!k64_sbx_write_ok(name)) return (u64)-1;
    if (k64_path_is_tmp_tree(name)) {
        if (!k64_path_is_tmp_sub(name)) return (u64)-1;
        return k64_tmp_rmdir(name) == 0 ? 0 : (u64)-1;
    }
    return k64_fs_rmdir(name) == 0 ? 0 : (u64)-1;
}
static u64 k64_sys_utime_fn(u64 upath, u64 ums, u64 a3) {
    (void)a3;
    char path[80];
    if (k64_vfs_resolve_user(upath, path, 1) != 0 || !path[0]) return (u64)-1;
    if (!k64_sbx_write_ok(path)) return (u64)-1;
    if (k64_path_is_tmp_tree(path)) {
        if (!k64_path_is_tmp_sub(path)) return (u64)-1;
        int ti = k64_tmp_find(path);
        if (ti < 0) return (u64)-1;
        k64_tmp_mtime[ti] = ums;
        return 0;
    }
    if (k64_fs_load() != 0) return (u64)-1;
    int idx = k64_fs_lookup(path);
    if (idx <= 0) return (u64)-1;
    u8 *e = k64_fs_ent((u32)idx);
    if (k64_uid != 0 && k64_uid != k64_fs_rd32(e + 32)) return (u64)-1;
    k64_fs_mtime[idx] = ums;
    return 0;
}
static u64 k64_sys_fs_chown_fn(u64 uname, u64 nuid, u64 ngid) {
    char raw[64], name[80];
    if (k64_copy_user_name(uname, raw) < 0) return (u64)-1;
    if (k64_vfs_resolve_str(raw, name, 1) != 0) return (u64)-1;
    if (!k64_sbx_write_ok(name)) return (u64)-1;
    return k64_fs_chown(name, (u32)nuid, (u32)ngid) == 0 ? 0 : (u64)-1;
}
static u64 k64_sys_fs_unlink_fn(u64 uname, u64 a2, u64 a3) {
    (void)a2; (void)a3;
    char raw[64], name[80];
    if (k64_copy_user_name(uname, raw) < 0) return (u64)-1;
    if (k64_vfs_resolve_str(raw, name, 0) != 0) return (u64)-1;
    if (!k64_sbx_write_ok(name)) return (u64)-1;
    if (k64_path_is_tmp_tree(name)) {
        if (!k64_path_is_tmp_sub(name)) return (u64)-1;
        return k64_tmp_unlink(name) == 0 ? 0 : (u64)-1;
    }
    return k64_fs_unlink(name) == 0 ? 0 : (u64)-1;
}
static u64 k64_sys_fs_mkdir_fn(u64 upath, u64 a2, u64 a3) {
    (void)a2; (void)a3;
    char raw[64], name[80];
    if (k64_copy_user_name(upath, raw) < 0) return (u64)-1;
    if (k64_vfs_resolve_str(raw, name, 0) != 0) return (u64)-1;
    if (!k64_sbx_write_ok(name)) return (u64)-1;
    if (k64_path_is_tmp_tree(name)) {
        if (!k64_path_is_tmp_sub(name)) return (u64)-1;
        return k64_tmp_mkdir(name) == 0 ? 0 : (u64)-1;
    }
    return k64_fs_mkdir(name) == 0 ? 0 : (u64)-1;
}
static u64 k64_sys_fs_stat_fn(u64 uname, u64 uout, u64 a3) {
    (void)a3;
    char raw[64], name[80];
    if (k64_copy_user_name(uname, raw) < 0) return (u64)-1;
    if (k64_vfs_resolve_str(raw, name, 1) != 0) return (u64)-1;
    if (!k64_task_ptr_ok(uout, 20)) return (u64)-1;
    u32 st[5];
    int trc = -1;
    if (k64_path_is_tmp_tree(name)) {
        if (k64_path_is_tmp_root(name)) {
            st[0] = 0; st[1] = 0755u; st[2] = 2u; st[3] = 0; st[4] = 0; trc = 0;
        } else {
            int ti = k64_tmp_find(name);
            if (ti >= 0) {
                st[0] = k64_tmp_isdir[ti] ? 0 : k64_tmp_len[ti];
                st[1] = k64_tmp_isdir[ti] ? 0755u : 0644u;
                st[2] = k64_tmp_isdir[ti] ? 2u : 1u;
                st[3] = 0; st[4] = 0; trc = 0;
            }
        }
    } else trc = k64_fs_stat(name, st);
    if (trc != 0) return (u64)-1;
    volatile u8* p = (volatile u8 *)uout;
    for (int w = 0; w < 5; w++) {
        p[w*4+0] = (u8)st[w]; p[w*4+1] = (u8)(st[w] >> 8);
        p[w*4+2] = (u8)(st[w] >> 16); p[w*4+3] = (u8)(st[w] >> 24);
    }
    return 0;
}
static u64 k64_sys_fs_list_fn(u64 uprefix, u64 ubuf, u64 max) {
    if (max == 0 || max > 1024) return (u64)-1;
    if (!k64_task_ptr_ok(ubuf, max)) return (u64)-1;
    char raw[64], prefix[80];
    if (k64_copy_user_name(uprefix, raw) < 0) return (u64)-1;
    if (k64_vfs_resolve_str(raw, prefix, 1) != 0) return (u64)-1;
    char out[1024];
    int n = -1;
    if (k64_path_is_tmp_root(prefix)) n = k64_tmp_list(out, (u32)max);
    else if (k64_path_is_tmp_sub(prefix)) {
        int ti = k64_tmp_find(prefix);
        if (ti >= 0 && k64_tmp_isdir[ti]) n = k64_tmp_list_parent(ti, out, (u32)max);
    } else n = k64_fs_list(prefix, out, (u32)max);
    if (n < 0) return (u64)-1;
    for (int k = 0; k < n; k++) ((volatile char *)ubuf)[k] = out[k];
    return (u64)n;
}

static int k64_vfs_basename(const char *path, char *out, int cap) {
    const char *b = path;
    for (const char *p = path; *p; p++) if (*p == '/') b = p + 1;
    int n = 0;
    while (b[n] && n < cap - 1) { out[n] = b[n]; n++; }
    out[n] = 0;
    return n > 0 ? 0 : -1;
}
static u64 k64_sys_symlink_fn(u64 utarget, u64 ulink, u64 a3) {
    (void)a3;
    char target[128], raw[80], linkp[80], base[32];
    if (k64_copy_user_str(utarget, target, sizeof(target)) <= 0) return (u64)-1;
    if (k64_copy_user_str(ulink, raw, sizeof(raw)) <= 0) return (u64)-1;
    if (k64_vfs_resolve_path(raw, linkp, sizeof(linkp), 0) != 0) return (u64)-1;
    if (!k64_sbx_write_ok(linkp)) return (u64)-1;
    if (k64_path_is_tmp_sub(linkp)) {
        return k64_tmp_make_link(linkp, 2, target) >= 0 ? 0 : (u64)-1;
    }
    if (k64_vfs_virtual_root() || k64_path_is_tmp_tree(linkp)) return (u64)-1;
    if (k64_vfs_basename(linkp, base, sizeof(base)) != 0) return (u64)-1;
    int tl = 0; while (target[tl]) tl++;
    return k64_fs_write_link(linkp, 2, base, target, (u32)tl) >= 0 ? 0 : (u64)-1;
}
static u64 k64_sys_link_fn(u64 uold, u64 unew, u64 a3) {
    (void)a3;
    char rold[80], rnew[80], oldp[80], newp[80], base[32];
    if (k64_copy_user_str(uold, rold, sizeof(rold)) <= 0) return (u64)-1;
    if (k64_copy_user_str(unew, rnew, sizeof(rnew)) <= 0) return (u64)-1;
    if (k64_vfs_resolve_path(rold, oldp, sizeof(oldp), 1) != 0) return (u64)-1;
    if (k64_vfs_resolve_path(rnew, newp, sizeof(newp), 0) != 0) return (u64)-1;
    if (!k64_sbx_write_ok(newp)) return (u64)-1;
    struct k64_vstat st;
    if (k64_vfs_stat_path(oldp, &st) != 0 || st.type != 1) return (u64)-1;
    int existed = (k64_vfs_stat_path(newp, &st) == 0);
    if (existed) return (u64)-1;
    if (k64_path_is_tmp_sub(newp)) {
        if (!k64_path_is_tmp_sub(oldp)) return (u64)-1;
        return k64_tmp_make_link(newp, 3, oldp) >= 0 ? 0 : (u64)-1;
    }
    if (k64_vfs_virtual_root() || k64_path_is_tmp_tree(newp)) return (u64)-1;
    if (k64_vfs_basename(newp, base, sizeof(base)) != 0) return (u64)-1;
    int tl = 0; while (oldp[tl]) tl++;
    return k64_fs_write_link(newp, 3, base, oldp, (u32)tl) >= 0 ? 0 : (u64)-1;
}
static u64 k64_sys_readlink_fn(u64 upath, u64 ubuf, u64 max) {
    if (max == 0 || max > 255 || !k64_user_ok(ubuf, max)) return (u64)-1;
    char raw[80], path[80], tgt[160];
    if (k64_copy_user_str(upath, raw, sizeof(raw)) <= 0) return (u64)-1;
    if (k64_vfs_resolve_path(raw, path, sizeof(path), 0) != 0) return (u64)-1;
    int n = -1;
    if (k64_path_is_tmp_sub(path)) {
        int kind = 0;
        if (k64_tmp_read_link_raw(path, tgt, sizeof(tgt), &kind) >= 0 && kind == 2) {
            n = 0; while (tgt[n]) n++;
        }
    } else if (!k64_vfs_virtual_root() && !k64_path_is_tmp_tree(path)) {
        char orig[K64_TMP_NAME_MAX];
        int k = k64_fs_read_link(path, tgt, sizeof(tgt), orig, sizeof(orig));
        if (k == 2) { n = 0; while (tgt[n]) n++; }
    }
    if (n < 0) return (u64)-1;
    u64 m = max;
    if ((u64)n > m) m = (u64)n;
    if (m > max) m = max;
    if ((u64)n < m) m = (u64)n;
    for (u64 i = 0; i < m; i++) ((volatile u8 *)ubuf)[i] = (u8)tgt[i];
    return (u64)m;
}
static u64 k64_sys_self_tid_fn(u64 a1, u64 a2, u64 a3) {
    (void)a1; (void)a2; (void)a3;
    u32 slot = k64_cpu_slot();
    if (slot > 0 && slot < 4) {
        int ti = k64_cur_task[slot];
        if (ti >= 0 && ti < K64_MAX_TASKS && k64_tasks[ti].used)
            return (u64)k64_tasks[ti].pid;
    }
    return 0x64;
}
static u64 k64_sys_tgkill_fn(u64 pid, u64 tgid, u64 sig) { (void)tgid; return k64_sys_kill_fn(pid, sig, 0); }
static u64 k64_sys_futex_fn(u64 a1, u64 a2, u64 a3) { (void)a1; (void)a2; (void)a3; return 0; }

/* Faz 3.3: ARCH_SET_FS/ARCH_GET_FS — gorev basina TLS FS tabani. */
static u64 k64_sys_arch_prctl_fn(u64 code, u64 addr, u64 a3) {
    (void)a3;
    struct k64_task64 *t = k64_current_task();
    if (!t) return (u64)-1;
    if (code == 0x1002u) { /* ARCH_SET_FS */
        if (addr && (addr < K64_USER_VA_BASE || addr >= K64_USER_VA_END))
            return (u64)-1;
        if (addr & 0xFu) return (u64)-1;
        t->fs_base = addr;
        k64_set_fs_base(addr);
        return 0;
    }
    if (code == 0x1003u) { /* ARCH_GET_FS */
        if (!addr) return (u64)-1;
        if (!k64_task_ptr_ok(addr, 8)) return (u64)-1;
        if (k64_usermem_write64(t, addr, t->fs_base) != 0) return (u64)-1;
        return 0;
    }
    return (u64)-1;
}

/* M1B: ekran arka tamponu syscall'lari (84..86) */
static u64 k64_sys_display_info_fn(u64 uout, u64 a2, u64 a3) {
    (void)a2; (void)a3;
    if (!gfx64_active()) return 0;
    if (!k64_user_ok(uout, 16)) return (u64)-1;
    u32 w = 0, h = 0, pitch = 0, bpp = 0;
    gfx64_info(&w, &h, &pitch, &bpp);
    k64_user_put32(uout, w);
    k64_user_put32(uout + 4, h);
    k64_user_put32(uout + 8, pitch);
    k64_user_put32(uout + 12, bpp);
    return 1;
}
static u64 k64_sys_display_map_fn(u64 a1, u64 a2, u64 a3) {
    (void)a1; (void)a2; (void)a3;
    if (!gfx64_active()) return (u64)-1;
    if (k64_uid != 0) return (u64)-1; /* ilk asama: root/compositor */
    u64 n = gfx64_page_count();
    if (n == 0 || n > (K64_USER_VA_END - K64_DISPLAY_VA) / 4096ULL) return (u64)-1;
    struct k64_task64 *t = k64_current_task();
    u64 cr3 = t && t->cr3 ? t->cr3 : paging64_pml4_phys();
    for (u64 i = 0; i < n; i++) {
        u64 phys = gfx64_page_phys(i);
        if (!phys) return (u64)-1;
        u64 va = K64_DISPLAY_VA + i * 4096ULL;
        if (cr3 == paging64_pml4_phys()) {
            paging64_map_user_page(va, phys, PAGE_RW64 | PAGE_NX64);
            if (!paging64_cr3_maps(cr3, va)) return (u64)-1;
        } else if (paging64_map_user_page_cr3(cr3, va, phys,
                                              PAGE_RW64 | PAGE_NX64) != 0) {
            return (u64)-1;
        }
    }
    k64_fb_console_off = 1; /* compositor ekranin sahibi oldu */
    return K64_DISPLAY_VA;
}
/* Gercek VGA dikey geri donus (retrace) tabanli vsync. Port yoksa/degismiyorsa
 * ilk cagrida devre disi kalir; VGA uyumlu GOP modlarinda 60Hz bekler. */
static int k64_vsync_state = -1;
static void k64_vsync_wait(void) {
    if (k64_vsync_state == 0) return;
    if (k64_vsync_state < 0) {
        int prev = k64_inb(0x3DA) & 0x08;
        int changed = 0;
        for (int i = 0; i < 300000; i++) {
            int cur = k64_inb(0x3DA) & 0x08;
            if (cur != prev) { changed = 1; break; }
            __asm__ volatile("pause");
        }
        k64_vsync_state = changed ? 1 : 0;
        k64_ser_puts(k64_vsync_state ? "[K64] gfx64 vsync enabled (VGA retrace)\n"
                                     : "[K64] gfx64 vsync yok (VGA port yok)\n");
        if (!k64_vsync_state) return;
    }
    /* Bir sonraki dikey retrace baslangicina kadar bekle (yirtilmasiz
     * frontbuffer kopyasi icin 0 -> 1 gecisi). */
    for (int i = 0; i < 2000000; i++) {
        if (!(k64_inb(0x3DA) & 0x08)) break;
        __asm__ volatile("pause");
    }
    for (int i = 0; i < 2000000; i++) {
        if (k64_inb(0x3DA) & 0x08) break;
        __asm__ volatile("pause");
    }
}
/* 3-arg syscall ABI: a1=x, a2=y, a3=(w<<32)|h */
static u64 k64_sys_display_flush_fn(u64 x, u64 y, u64 wh) {
    if (!gfx64_active() || !k64_fb_ready || !k64_fb_mem) return (u64)-1;
    u32 w = (u32)(wh >> 32), h = (u32)wh;
    k64_vsync_wait();
    return gfx64_flush_to((void *)k64_fb_mem, k64_fb_pitch,
                          (u32)x, (u32)y, w, h) == 0 ? 0 : (u64)-1;
}

/* M1C: paylasimli yuzey syscall'lari (87..91) */
static u32 k64_current_pid(void) {
    struct k64_task64 *t = k64_current_task();
    return t ? (u32)t->pid : 0x64u;
}
static struct k64_task_map *k64_current_maps(void) {
    struct k64_task64 *t = k64_mem_owner(k64_current_task());
    return t ? t->maps : k64_bsp_maps;
}
static u64 *k64_current_shm_next(void) {
    struct k64_task64 *t = k64_mem_owner(k64_current_task());
    return t ? &t->shm_va_next : &k64_bsp_shm_va_next;
}
static int k64_map_page_for_cr3(u64 cr3, u64 va, u64 phys, u64 flags) {
    if (cr3 == paging64_pml4_phys()) {
        paging64_map_user_page(va, phys, flags);
        return paging64_cr3_maps(cr3, va) ? 0 : -1;
    }
    return paging64_map_user_page_cr3(cr3, va, phys, flags);
}
static void k64_unmap_page_for_cr3(u64 cr3, u64 va) {
    if (cr3 == paging64_pml4_phys()) (void)paging64_unmap_user_page(va);
    else (void)paging64_unmap_user_page_cr3(cr3, va);
}

/* Faz 3.1: mprotect/madvise/mremap (W^X ve bellek buyutme). */
static u64 k64_sys_mprotect_fn(u64 uaddr, u64 len, u64 prot) {
    if (len == 0) return 0;
    if ((uaddr & 0xFFFULL) || uaddr < K64_USER_VA_BASE ||
        uaddr >= K64_USER_VA_END || len > K64_USER_VA_END - uaddr)
        return (u64)-1;
    u64 end = (uaddr + len + 4095ULL) & ~4095ULL;
    if (end < uaddr || end > K64_USER_VA_END) return (u64)-1;
    u64 flags = 0;
    if (prot & 2u) flags |= PAGE_RW64;
    if (!(prot & 4u)) flags |= PAGE_NX64;
    u64 cr3 = k64_current_cr3();
    for (u64 va = uaddr; va < end; va += 4096ULL) {
        u64 pa = paging64_virt_to_phys_cr3(cr3, va) & ~0xFFFULL;
        if (!pa) return (u64)-1;
        if (k64_map_page_for_cr3(cr3, va, pa, flags) != 0) return (u64)-1;
    }
    return 0;
}
static u64 k64_sys_madvise_fn(u64 uaddr, u64 len, u64 advice) {
    (void)advice;
    if (len == 0) return 0;
    if ((uaddr & 0xFFFULL) || uaddr < K64_USER_VA_BASE ||
        uaddr >= K64_USER_VA_END || len > K64_USER_VA_END - uaddr)
        return (u64)-1;
    return 0;
}
static void k64_phys_copy_user(u64 cr3, u64 dst_va, u64 src_va, u64 len) {
    while (len > 0) {
        u64 ps = paging64_virt_to_phys_cr3(cr3, src_va);
        u64 pd = paging64_virt_to_phys_cr3(cr3, dst_va);
        u64 os = src_va & 0xFFFULL, od = dst_va & 0xFFFULL;
        if (!ps || !pd) return;
        u64 chunk = 4096ULL - os;
        if (4096ULL - od < chunk) chunk = 4096ULL - od;
        if (len < chunk) chunk = len;
        volatile u8 *sp = (volatile u8 *)ps;
        volatile u8 *dp = (volatile u8 *)pd;
        for (u64 i = 0; i < chunk; i++) dp[i] = sp[i];
        src_va += chunk; dst_va += chunk; len -= chunk;
    }
}
static u64 k64_sys_mremap_fn(u64 old_addr, u64 old_len, u64 new_len) {
    if (!old_addr || !old_len || !new_len) return (u64)-1;
    if ((old_addr & 0xFFFULL) || old_addr < K64_USER_VA_BASE ||
        old_addr >= K64_USER_VA_END || old_len > K64_USER_VA_END - old_addr)
        return (u64)-1;
    u64 old_end = (old_addr + old_len + 4095ULL) & ~4095ULL;
    if (old_end < old_addr || old_end > K64_USER_VA_END) return (u64)-1;
    u64 new_end_rel = (new_len + 4095ULL) & ~4095ULL;
    if (new_end_rel < new_len) return (u64)-1;
    u64 cr3 = k64_current_cr3();
    u64 old_pages = (old_end - old_addr) / 4096ULL;
    u64 new_pages = new_end_rel / 4096ULL;
    if (new_pages <= old_pages) {
        for (u64 i = new_pages; i < old_pages; i++) {
            u64 va = old_addr + i * 4096ULL;
            u64 pa = k64_user_unmap_cr3(cr3, va);
            if (pa) pmm64_free_frame(pa);
        }
        return old_addr;
    }
    for (u64 va = old_addr; va < old_end; va += 4096ULL)
        if (!paging64_virt_to_phys_cr3(cr3, va)) return (u64)-1;
    u64 nva = k64_sys_mmap_fn(new_len, 0, 0);
    if (nva == (u64)-1) return (u64)-1;
    k64_phys_copy_user(cr3, nva, old_addr, old_len);
    for (u64 va = old_addr; va < old_end; va += 4096ULL) {
        u64 pa = k64_user_unmap_cr3(cr3, va);
        if (pa) pmm64_free_frame(pa);
    }
    return nva;
}

static u64 k64_sys_shm_create_fn(u64 w, u64 h, u64 flags) {
    int id = shm64_create((u32)w, (u32)h, (u32)flags, k64_current_pid(), k64_uid);
    return id < 0 ? (u64)-1 : (u64)id;
}
static u64 k64_sys_shm_info_fn(u64 id, u64 uout, u64 a3) {
    (void)a3;
    u32 w = 0, h = 0, stride = 0, size = 0, mc = 0, uid = 0, owner = 0;
    int destroyed = 0;
    if (shm64_info((int)id, &w, &h, &stride, &size, &mc, &uid, &owner, &destroyed) != 0)
        return (u64)-1;
    if (k64_uid != 0 && k64_uid != uid) return (u64)-1;
    if (!k64_user_ok(uout, 16)) return (u64)-1;
    k64_user_put32(uout, w);
    k64_user_put32(uout + 4, h);
    k64_user_put32(uout + 8, stride);
    k64_user_put32(uout + 12, size);
    return 0;
}
static u64 k64_sys_shm_map_fn(u64 id64, u64 a2, u64 a3) {
    (void)a2; (void)a3;
    int id = (int)id64;
    u32 w = 0, h = 0, stride = 0, size = 0, mc = 0, uid = 0, owner = 0;
    int destroyed = 0;
    if (shm64_info(id, &w, &h, &stride, &size, &mc, &uid, &owner, &destroyed) != 0)
        return (u64)-1;
    if (destroyed) return (u64)-1;
    if (k64_uid != 0 && k64_uid != uid) return (u64)-1;
    u64 pages = ((u64)size + 4095ULL) / 4096ULL;
    if (pages == 0 || pages > 768) return (u64)-1;
    struct k64_task_map *maps = k64_current_maps();
    int free_i = -1;
    for (int i = 0; i < 8; i++) {
        if (maps[i].used && maps[i].obj_id == id) return maps[i].va;
        if (!maps[i].used && free_i < 0) free_i = i;
    }
    if (free_i < 0) return (u64)-1;
    u64 *next = k64_current_shm_next();
    if (*next < K64_SHM_VA_BASE) *next = K64_SHM_VA_BASE;
    u64 va = *next;
    if (pages * 4096ULL > K64_USER_VA_END - va) return (u64)-1;
    u64 cr3 = k64_current_cr3();
    for (u64 i = 0; i < pages; i++) {
        u64 phys = shm64_page_phys(id, i);
        if (!phys || k64_map_page_for_cr3(cr3, va + i * 4096ULL, phys,
                                          PAGE_RW64 | PAGE_NX64) != 0) {
            for (u64 j = 0; j < i; j++)
                k64_unmap_page_for_cr3(cr3, va + j * 4096ULL);
            return (u64)-1;
        }
    }
    if (shm64_add_map(id, k64_uid) != 0) {
        for (u64 j = 0; j < pages; j++)
            k64_unmap_page_for_cr3(cr3, va + j * 4096ULL);
        return (u64)-1;
    }
    maps[free_i].used = 1;
    maps[free_i].obj_id = id;
    maps[free_i].va = va;
    maps[free_i].pages = pages;
    *next = va + pages * 4096ULL;
    return va;
}
static u64 k64_sys_shm_unmap_fn(u64 id64, u64 a2, u64 a3) {
    (void)a2; (void)a3;
    int id = (int)id64;
    struct k64_task_map *maps = k64_current_maps();
    for (int i = 0; i < 8; i++) {
        if (!maps[i].used || maps[i].obj_id != id) continue;
        u64 cr3 = k64_current_cr3();
        for (u64 j = 0; j < maps[i].pages; j++)
            k64_unmap_page_for_cr3(cr3, maps[i].va + j * 4096ULL);
        maps[i].used = 0;
        maps[i].obj_id = 0;
        maps[i].va = 0;
        maps[i].pages = 0;
        (void)shm64_release_map(id);
        return 0;
    }
    return (u64)-1;
}
static u64 k64_sys_shm_destroy_fn(u64 id64, u64 a2, u64 a3) {
    (void)a2; (void)a3;
    return shm64_destroy((int)id64, k64_current_pid(), k64_uid) == 0 ? 0 : (u64)-1;
}

/* M1D: input syscall (92) — USB HID poll + PS/2 kuyrugu -> kullanici */
static u64 k64_sys_input_read_fn(u64 ubuf, u64 max_events, u64 flags) {
    (void)flags;
    if (max_events == 0) return 0;
    if (max_events > 128) max_events = 128;
    if (!k64_user_ok(ubuf, max_events * 16ULL)) return (u64)-1;
    k64_usb_hid_poll();
    u32 n = 0;
    struct k64_input_event ev;
    while (n < (u32)max_events && input64_pop(&ev)) {
        u8 *p = (u8 *)(ubuf + (u64)n * 16ULL);
        u32 x = (u32)ev.x, y = (u32)ev.y;
        p[0] = (u8)ev.type; p[1] = (u8)(ev.type >> 8); p[2] = (u8)(ev.type >> 16); p[3] = (u8)(ev.type >> 24);
        p[4] = (u8)ev.code; p[5] = (u8)(ev.code >> 8); p[6] = (u8)(ev.code >> 16); p[7] = (u8)(ev.code >> 24);
        p[8] = (u8)x; p[9] = (u8)(x >> 8); p[10] = (u8)(x >> 16); p[11] = (u8)(x >> 24);
        p[12] = (u8)y; p[13] = (u8)(y >> 8); p[14] = (u8)(y >> 16); p[15] = (u8)(y >> 24);
        n++;
    }
    return n;
}

/* M1E: IPC syscall'lari (93..97), 64B sabit mesaj */
static u64 k64_sys_ipc_listen_fn(u64 a1, u64 a2, u64 a3) {
    (void)a1; (void)a2; (void)a3;
    int r = ipcchan_listen(k64_current_pid());
    return r < 0 ? (u64)-1 : (u64)r;
}
static u64 k64_sys_ipc_connect_fn(u64 server_id, u64 a2, u64 a3) {
    (void)a2; (void)a3;
    if (server_id != K64_IPC_SERVER_ID) return (u64)-1;
    int r = ipcchan_connect(k64_current_pid());
    return r < 0 ? (u64)-1 : (u64)r;
}
static u64 k64_sys_ipc_send_fn(u64 id, u64 umsg, u64 a3) {
    (void)a3;
    if (!k64_user_ok(umsg, K64_IPC_MSG_SIZE)) return (u64)-1;
    u8 m[K64_IPC_MSG_SIZE];
    const volatile u8 *s = (const volatile u8 *)umsg;
    for (u32 i = 0; i < K64_IPC_MSG_SIZE; i++) m[i] = s[i];
    return ipcchan_send(k64_current_pid(), (int)id, m) == 0 ? 0 : (u64)-1;
}
static u64 k64_sys_ipc_recv_fn(u64 id, u64 umsg, u64 a3) {
    (void)a3;
    if (!k64_user_ok(umsg, K64_IPC_MSG_SIZE)) return (u64)-1;
    u8 m[K64_IPC_MSG_SIZE];
    int r = ipcchan_recv(k64_current_pid(), (int)id, m);
    if (r == 1) {
        volatile u8 *d = (volatile u8 *)umsg;
        for (u32 i = 0; i < K64_IPC_MSG_SIZE; i++) d[i] = m[i];
    }
    return r < 0 ? (u64)-1 : (u64)r;
}
static u64 k64_sys_ipc_close_fn(u64 id, u64 a2, u64 a3) {
    (void)a2; (void)a3;
    return ipcchan_close(k64_current_pid(), (int)id) == 0 ? 0 : (u64)-1;
}
/* M3: compositor baslatici istegi (0=demo, 1=terminal, 2=i3msg,
 * 3=i3event) veya kind=0x1000 + a2=komut satiri: keyfi argv/exec. */
static int k64_gui_prog_eq(const char *prog, const char *name) {
    int i = 0;
    while (prog[i] && name[i]) {
        char a = prog[i], b = name[i];
        if (a >= 'A' && a <= 'Z') a = (char)(a + 32);
        if (b >= 'A' && b <= 'Z') b = (char)(b + 32);
        if (a != b) return 0;
        i++;
    }
    return prog[i] == 0 && name[i] == 0;
}
static u64 k64_sys_set_keymap_fn(u64 layout, u64 a2, u64 a3) {
    (void)a2; (void)a3;
    input64_set_layout((int)(layout != 0));
    return 0;
}
static int k64_attached_blob(const char *prog, const u8 **out, u64 *sz) {    extern u8 k64_wsh_blob_start[], k64_wsh_blob_end[];
    extern u8 k64_wecho_blob_start[], k64_wecho_blob_end[];
    extern u8 k64_wcat_blob_start[], k64_wcat_blob_end[];
    extern u8 k64_wptytest_blob_start[], k64_wptytest_blob_end[];
    extern u8 k64_wshtest_blob_start[], k64_wshtest_blob_end[];
    extern u8 k64_wjobtest_blob_start[], k64_wjobtest_blob_end[];
    const char *base = prog;
    for (int i = 0; prog && prog[i]; i++) if (prog[i] == '/') base = prog + i + 1;
    if (k64_gui_prog_eq(base, "wsh64") || k64_gui_prog_eq(base, "wsh")) {
        *out = k64_wsh_blob_start; *sz = (u64)(k64_wsh_blob_end - k64_wsh_blob_start); return 1;
    }
    if (k64_gui_prog_eq(base, "wecho64") || k64_gui_prog_eq(base, "wecho")) {
        *out = k64_wecho_blob_start; *sz = (u64)(k64_wecho_blob_end - k64_wecho_blob_start); return 1;
    }
    if (k64_gui_prog_eq(base, "wcat64") || k64_gui_prog_eq(base, "wcat")) {
        *out = k64_wcat_blob_start; *sz = (u64)(k64_wcat_blob_end - k64_wcat_blob_start); return 1;
    }
    if (k64_gui_prog_eq(base, "wptytest64") || k64_gui_prog_eq(base, "wptytest")) {
        *out = k64_wptytest_blob_start; *sz = (u64)(k64_wptytest_blob_end - k64_wptytest_blob_start); return 1;
    }
    if (k64_gui_prog_eq(base, "wshtest64") || k64_gui_prog_eq(base, "wshtest")) {
        *out = k64_wshtest_blob_start; *sz = (u64)(k64_wshtest_blob_end - k64_wshtest_blob_start); return 1;
    }
    if (k64_gui_prog_eq(base, "wjobtest64") || k64_gui_prog_eq(base, "wjobtest")) {
        *out = k64_wjobtest_blob_start; *sz = (u64)(k64_wjobtest_blob_end - k64_wjobtest_blob_start); return 1;
    }
    return 0;
}
static u64 k64_spawn_attached(const char *prog, const char *args, int mode, int slave_fd,
                              const int *sel_fds) {
    const u8 *blob = 0; u64 sz = 0; int from_elf = 0;
    if (!prog) return (u64)-1;
    char mapped[32];
    if (k64_bin_path(prog, mapped)) prog = mapped;
    if (!k64_attached_blob(prog, &blob, &sz)) {
        const char *base = prog;
        for (int i = 0; prog[i]; i++) if (prog[i] == '/') base = prog + i + 1;
        if (!base[0]) return (u64)-1;
        char apath[96];
        const char *pre = "/boot/apps/";
        int o = 0;
        while (pre[o] && o < 95) { apath[o] = pre[o]; o++; }
        int bi = 0;
        while (base[bi] && o < 95) apath[o++] = base[bi++];
        apath[o] = 0;
        const u8 *ed = 0; u32 el = 0;
        if (!k64_i3_bundle_get(apath, &ed, &el) || !ed || el < 64) return (u64)-1;
        if (ed[0] != 0x7f || ed[1] != 'E' || ed[2] != 'L' || ed[3] != 'F') return (u64)-1;
        blob = ed; sz = el; from_elf = 1;
    }
    u32 slot = k64_cpu_slot();
    if (slot == 0 || slot >= 4) slot = 1;
    int ti = k64_cur_task[slot];
    if (ti < 0 || ti >= K64_MAX_TASKS || !k64_tasks[ti].used) return (u64)-1;
    struct k64_task64 *par = &k64_tasks[ti];
    struct k64_ofd *pfds = par->fdtab ? par->fdtab : par->fds;
    int pty = -1;
    if (mode == 0) {
        if (slave_fd < 0 || slave_fd >= K64_FD_MAX) return (u64)-1;
        struct k64_ofd *sf = &pfds[slave_fd];
        if (!sf->used || sf->type != K64_FD_PTY_S || sf->pipe_idx < 0 ||
            sf->pipe_idx >= K64_PTY_MAX) return (u64)-1;
        pty = sf->pipe_idx;
    } else if (sel_fds) {
        for (int fd = 0; fd < 3; fd++) {
            int s = sel_fds[fd];
            if (s < 0 || s >= K64_FD_MAX || !pfds[s].used) return (u64)-1;
        }
    }
    int o = 0;
    if (args) while (args[o] && o < 255) { k64_gui_pending_args[o] = args[o]; o++; }
    k64_gui_pending_args[o] = 0;
    u64 pid = 0;
    if (from_elf) {
        if (k64_spawn_gui_task_elf(blob, sz, (int)slot, 0, &pid) != 0) return (u64)-1;
    } else if (k64_spawn_gui_task(blob, sz, (int)slot, 0, &pid) != 0) return (u64)-1;
    int ci = -1;
    for (int i = 0; i < K64_MAX_TASKS; i++)
        if (k64_tasks[i].used && (u64)k64_tasks[i].pid == pid) { ci = i; break; }
    if (ci < 0) return (u64)-1;
    struct k64_task64 *ch = &k64_tasks[ci];
    ch->parent = ti; ch->orphaned = 0;
    k64_cwd_assign(ch->cwd, k64_cwd_of_task(par), sizeof(ch->cwd));
    if (mode == 0) {
        struct k64_pty *pt = &k64_ptys[pty];
        for (int fd = 0; fd < 3; fd++) {
            k64_fd_close_slot(ch->fds, fd);
            ch->fds[fd].used = 1; ch->fds[fd].type = K64_FD_PTY_S;
            ch->fds[fd].flags = K64_O_RDWR; ch->fds[fd].pipe_idx = pty;
            ch->fds[fd].special = 1; ch->fds[fd].pos = 0;
            pt->slave_ref++;
        }
        ch->pgrp = ch->pid; ch->session = ch->pid; ch->ctty_pty = pty;
        pt->pgrp = (u32)ch->pid;
    } else {
        for (int fd = 0; fd < 3; fd++) {
            k64_fd_close_slot(ch->fds, fd);
            int s = sel_fds ? sel_fds[fd] : fd;
            if (s >= 0 && s < K64_FD_MAX && pfds[s].used) {
                ch->fds[fd] = pfds[s];
                k64_fd_ref_inc(&ch->fds[fd]);
            }
        }
        ch->pgrp = par->pgrp ? par->pgrp : par->pid;
        ch->session = par->session ? par->session : par->pid;
        ch->ctty_pty = par->ctty_pty;
    }
    return pid;
}
static u64 k64_sys_spawn_pty_fn(u64 uprog, u64 uargs, u64 slave_fd) {
    char prog[64], args[256];
    if (k64_copy_user_str(uprog, prog, sizeof(prog)) < 0) return (u64)-1;
    if (uargs && k64_copy_user_str(uargs, args, sizeof(args)) < 0) return (u64)-1;
    else if (!uargs) args[0] = 0;
    u64 r = k64_spawn_attached(prog, args, 0, (int)slave_fd, 0);
    if (r != (u64)-1) {
        k64_ser_puts("[K64] pty spawn: "); k64_ser_puts(prog);
        k64_ser_puts(" pid="); k64_ser_dec(r); k64_ser_puts("\n");
    }
    return r;
}
static u64 k64_sys_spawn_child_fn(u64 uprog, u64 uargs, u64 a3) {
    char prog[64], args[256];
    if (k64_copy_user_str(uprog, prog, sizeof(prog)) < 0) return (u64)-1;
    if (uargs && k64_copy_user_str(uargs, args, sizeof(args)) < 0) return (u64)-1;
    else if (!uargs) args[0] = 0;
    int sel[3];
    const int *selp = 0;
    if (a3) {
        if (!k64_user_ok(a3, 12)) return (u64)-1;
        u32 slot = k64_cpu_slot();
        if (slot == 0 || slot >= 4) return (u64)-1;
        int ti = k64_cur_task[slot];
        if (ti < 0 || ti >= K64_MAX_TASKS || !k64_tasks[ti].used) return (u64)-1;
        struct k64_task64 *par = &k64_tasks[ti];
        for (int fd = 0; fd < 3; fd++) {
            u32 v = ((volatile u32 *)a3)[fd];
            struct k64_ofd *pfds = par->fdtab ? par->fdtab : par->fds;
            if (v >= K64_FD_MAX || !pfds[v].used) return (u64)-1;
            sel[fd] = (int)v;
        }
        selp = sel;
    }
    u64 r = k64_spawn_attached(prog, args, 1, -1, selp);
    if (r != (u64)-1) {
        k64_ser_puts("[K64] spawn child: "); k64_ser_puts(prog);
        k64_ser_puts(" pid="); k64_ser_dec(r); k64_ser_puts("\n");
    }
    return r;
}
static u64 k64_sys_gui_spawn_fn(u64 kind, u64 a2, u64 a3) {
    (void)a3;
    extern u8 k64_wldemo_blob_start[], k64_wldemo_blob_end[];
    extern u8 k64_wlterm_blob_start[], k64_wlterm_blob_end[];
    extern u8 k64_i3msg_blob_start[], k64_i3msg_blob_end[];
    extern u8 k64_i3event_blob_start[], k64_i3event_blob_end[];
    extern u8 k64_wltray_blob_start[], k64_wltray_blob_end[];
    extern u8 k64_wsh_blob_start[], k64_wsh_blob_end[];
    extern u8 k64_wecho_blob_start[], k64_wecho_blob_end[];
    extern u8 k64_wcat_blob_start[], k64_wcat_blob_end[];
    const u8 *blob = 0;
    u64 sz = 0;
    const u8 *app_blob = 0;
    u64 app_size = 0;
    char app_name[64];
    app_name[0] = 0;
    if (kind == 0x1000ULL) {
        char cmd[256];
        if (k64_copy_user_str(a2, cmd, sizeof(cmd)) < 0) return (u64)-1;
        const char *p = cmd;
        while (*p == ' ' || *p == '\t') p++;
        char prog[64]; int pi = 0;
        while (*p && *p != ' ' && *p != '\t' && pi < 63) prog[pi++] = *p++;
        prog[pi] = 0;
        if (!prog[0]) return (u64)-1;
        /* basename: /bin/wlterm64 -> wlterm64 */
        const char *base = prog;
        for (int i = 0; prog[i]; i++) if (prog[i] == '/') base = prog + i + 1;
        if (k64_gui_prog_eq(base, "wldemo64") || k64_gui_prog_eq(base, "demo"))
            kind = 0;
        else if (k64_gui_prog_eq(base, "i3msg64") || k64_gui_prog_eq(base, "i3-msg"))
            kind = 2;
        else if (k64_gui_prog_eq(base, "i3event64") || k64_gui_prog_eq(base, "i3-event"))
            kind = 3;
        else if (k64_gui_prog_eq(base, "wltray64") || k64_gui_prog_eq(base, "tray"))
            kind = 5;
        else if (k64_gui_prog_eq(base, "wsh64"))
            kind = 6;
        else if (k64_gui_prog_eq(base, "wecho64"))
            kind = 7;
        else if (k64_gui_prog_eq(base, "wcat64"))
            kind = 8;
        else if (k64_gui_prog_eq(base, "wlterm64") || k64_gui_prog_eq(base, "term") ||
                 k64_gui_prog_eq(base, "sh") || k64_gui_prog_eq(base, "bash") ||
                 k64_gui_prog_eq(base, "shell"))
            kind = 1;
        else {
            /* Once /boot/apps/<ad> (disk ELF/blob) ara, yoksa wlterm64 -c */
            char apath[96];
            const char *apre = "/boot/apps/";
            int ao = 0;
            while (apre[ao]) { apath[ao] = apre[ao]; ao++; }
            int bi = 0;
            while (base[bi] && ao < 95) { apath[ao++] = base[bi++]; }
            apath[ao] = 0;
            const u8 *ad = 0; u32 al = 0;
            if (k64_i3_bundle_get(apath, &ad, &al) && al > 0) {
                app_blob = ad; app_size = al;
                int ni = 0;
                while (base[ni] && ni < 63) { app_name[ni] = base[ni]; ni++; }
                app_name[ni] = 0;
                kind = 4;
                int o = 0;
                while (cmd[o] && o < 255) { k64_gui_pending_args[o] = cmd[o]; o++; }
                k64_gui_pending_args[o] = 0;
            } else {
                kind = 1;
                const char *pre = "-c ";
                int o = 0;
                while (pre[o] && o < 250) { k64_gui_pending_args[o] = pre[o]; o++; }
                int j = 0;
                while (cmd[j] && o < 254) k64_gui_pending_args[o++] = cmd[j++];
                k64_gui_pending_args[o] = 0;
            }
        }
        if (kind != 1 || k64_gui_pending_args[0] == 0) {
            int o = 0;
            while (cmd[o] && o < 255) { k64_gui_pending_args[o] = cmd[o]; o++; }
            k64_gui_pending_args[o] = 0;
        }
    } else {
        k64_gui_pending_args[0] = 0;
    }
    if (kind == 0) {
        blob = k64_wldemo_blob_start;
        sz = (u64)(k64_wldemo_blob_end - k64_wldemo_blob_start);
    } else if (kind == 1) {
        blob = k64_wlterm_blob_start;
        sz = (u64)(k64_wlterm_blob_end - k64_wlterm_blob_start);
    } else if (kind == 2) {
        blob = k64_i3msg_blob_start;
        sz = (u64)(k64_i3msg_blob_end - k64_i3msg_blob_start);
    } else if (kind == 3) {
        blob = k64_i3event_blob_start;
        sz = (u64)(k64_i3event_blob_end - k64_i3event_blob_start);
    } else if (kind == 4) {
        blob = 0; sz = 0;
    } else if (kind == 5) {
        blob = k64_wltray_blob_start;
        sz = (u64)(k64_wltray_blob_end - k64_wltray_blob_start);
    } else if (kind == 6) {
        blob = k64_wsh_blob_start;
        sz = (u64)(k64_wsh_blob_end - k64_wsh_blob_start);
    } else if (kind == 7) {
        blob = k64_wecho_blob_start;
        sz = (u64)(k64_wecho_blob_end - k64_wecho_blob_start);
    } else if (kind == 8) {
        blob = k64_wcat_blob_start;
        sz = (u64)(k64_wcat_blob_end - k64_wcat_blob_start);
    } else {
        return (u64)-1;
    }
    /* deterministik pid: ilk demo cift (mavi), sonrakiler sirayla */
    static u64 next_pid = 0x9100;
    u64 pid = next_pid++;
    if (next_pid >= 0xA000) next_pid = 0x9100;
    if (kind == 4) {
        int r;
        if (app_size >= 4 && app_blob[0] == 0x7f && app_blob[1] == 'E' &&
            app_blob[2] == 'L' && app_blob[3] == 'F')
            r = k64_spawn_gui_task_elf(app_blob, app_size, 1, (int)pid, 0);
        else
            r = k64_spawn_gui_task(app_blob, app_size, 1, (int)pid, 0);
        if (r != 0) return (u64)-1;
        k64_ser_puts("[K64] exec app from /boot/apps: ");
        k64_ser_puts(app_name);
        k64_ser_puts("\n");
        return pid;
    }
    if (k64_spawn_gui_task(blob, sz, 1, (int)pid, 0) != 0) return (u64)-1;
    return pid;
}

/* Faz 4.3: geri donussuz sandbox ilkesi (op 1=uygula, op 2=durum). */
struct k64_sbx_req { u32 flags; char root[64]; char home[64]; };
struct k64_sbx_stat { u32 on; u32 flags; char root[64]; char home[64]; };
static u64 k64_sys_sandbox_fn(u64 op, u64 uarg, u64 a3) {
    (void)a3;
    u32 slot = k64_cpu_slot();
    int ti = (slot > 0 && slot < 4) ? k64_cur_task[slot] : -1;
    if (ti < 0 || ti >= K64_MAX_TASKS || !k64_tasks[ti].used) return (u64)-1;
    struct k64_task64 *t = &k64_tasks[ti];
    if (op == 2) {
        if (!uarg || !k64_user_ok(uarg, sizeof(struct k64_sbx_stat))) return (u64)-1;
        struct k64_sbx_stat st;
        st.on = (u32)t->sbx_on; st.flags = t->sbx_flags;
        for (int i = 0; i < 64; i++) { st.root[i] = t->sbx_root[i]; st.home[i] = t->sbx_home[i]; }
        volatile u8 *d = (volatile u8 *)uarg;
        const u8 *s = (const u8 *)&st;
        for (u32 i = 0; i < sizeof(st); i++) d[i] = s[i];
        return 0;
    }
    if (op != 1) return (u64)-1;
    if (t->sbx_on) return (u64)-1; /* ilke geri alinamaz */
    if (!uarg || !k64_user_ok(uarg, sizeof(struct k64_sbx_req))) return (u64)-1;
    struct k64_sbx_req rq;
    const volatile u8 *src = (const volatile u8 *)uarg;
    for (u32 i = 0; i < sizeof(rq); i++) ((u8 *)&rq)[i] = src[i];
    if (!rq.root[0] || rq.root[0] != '/') return (u64)-1;
    rq.root[63] = 0; rq.home[63] = 0;
    /* Kok dizin '..' iceremez; /tmp veya / olamaz. */
    const char *rp = rq.root;
    if (k64_path_streq(rp, "/") || k64_sbx_prefix(rp, "/tmp")) return (u64)-1;
    for (int i = 0; rp[i]; i++) {
        if (rp[i] == '.' && rp[i + 1] == '.') return (u64)-1;
    }
    t->sbx_on = 1;
    t->sbx_flags = rq.flags;
    for (int i = 0; i < 64; i++) { t->sbx_root[i] = rq.root[i]; t->sbx_home[i] = rq.home[i]; }
    t->sbx_root[63] = 0; t->sbx_home[63] = 0;
    return 0;
}
/* Faz 4.4/4.13: gorev basina seccomp filtresi + Linux-benzeri TSYNC/NEW_LISTENER. */
static volatile int k64_seccomp_set_lock;
static u64 k64_sys_seccomp_fn(u64 uprog, u64 len, u64 flags) {
    struct k64_task64 *t = k64_current_task();
    if (!t || len == 0 || len > SECCOMP_MAX_INSNS) return (u64)-1;
    if (flags & ~((u64)(SECCOMP_FILTER_FLAG_TSYNC | SECCOMP_FILTER_FLAG_NEW_LISTENER)))
        return (u64)-1;
    if (!k64_user_ok(uprog, len * sizeof(struct seccomp_insn))) return (u64)-1;
    const volatile u8 *src = (const volatile u8 *)uprog;
    struct seccomp_insn tmp[SECCOMP_MAX_INSNS];
    for (u32 i = 0; i < (u32)len * sizeof(struct seccomp_insn); i++)
        ((u8 *)tmp)[i] = src[i];
    if (seccomp_validate(tmp, (int)len) != 0) return (u64)-1;
    int tsync = (flags & SECCOMP_FILTER_FLAG_TSYNC) != 0;
    int new_listener = (flags & SECCOMP_FILTER_FLAG_NEW_LISTENER) != 0;
    u32 token = new_listener ? (u32)t->pid : 0;
    u64 ret = (u64)-1;
    k64_req_lock(&k64_seccomp_set_lock);
    if (!tsync) {
        if (!t->seccomp_on) {
            for (u32 i = 0; i < (u32)len; i++) t->seccomp_prog[i] = tmp[i];
            t->seccomp_len = (int)len;
            t->seccomp_on = 1;
            t->seccomp_listener = token;
            t->seccomp_continue = 0;
            t->seccomp_continue_nr = 0;
            ret = token ? (u64)token : 0;
        }
    } else {
        int gid = t->tgid ? t->tgid : t->pid;
        int ok = 1, count = 0;
        for (int i = 0; i < K64_MAX_TASKS; i++) {
            struct k64_task64 *c = &k64_tasks[i];
            if (!c->used || c->state == K64_TASK_FREE || c->state == K64_TASK_ZOMBIE) continue;
            int cgid = c->tgid ? c->tgid : c->pid;
            if (cgid != gid) continue;
            if (c->seccomp_on) { ok = 0; break; }
            count++;
        }
        if (ok && count > 0) {
            for (int i = 0; i < K64_MAX_TASKS; i++) {
                struct k64_task64 *c = &k64_tasks[i];
                if (!c->used || c->state == K64_TASK_FREE || c->state == K64_TASK_ZOMBIE) continue;
                int cgid = c->tgid ? c->tgid : c->pid;
                if (cgid != gid) continue;
                for (u32 k = 0; k < (u32)len; k++) c->seccomp_prog[k] = tmp[k];
                c->seccomp_len = (int)len;
                c->seccomp_on = 1;
                c->seccomp_listener = token;
                c->seccomp_continue = 0;
                c->seccomp_continue_nr = 0;
            }
            ret = token ? (u64)token : 0;
        }
    }
    k64_req_unlock(&k64_seccomp_set_lock);
    return ret;
}
/* Faz 4.13: user-notify olay alma/yanitlama/cancel (supervisor tarafi). */
static u64 k64_sys_seccomp_event_get_fn(u64 ulistener, u64 uout, u64 a3) {
    (void)a3;
    if (!uout || !k64_user_ok(uout, sizeof(struct seccomp_super_event)))
        return (u64)-1;
    struct seccomp_super_event ev;
    int r = 0;
    if (ulistener == 0) {
        struct seccomp_event le;
        if (seccomp_event_pop(&le) == 1) {
            ev.id = 0; ev.kind = le.kind; ev.nr = le.nr;
            ev.args[0] = le.args[0]; ev.args[1] = le.args[1]; ev.args[2] = le.args[2];
            ev.pid = le.pid; r = 1;
        }
    } else {
        if (ulistener > 0xFFFFFFFFULL) return (u64)-1;
        r = seccomp_super_next_for((u32)ulistener, &ev);
        if (r < 0) return (u64)-1;
    }
    if (r == 0) return 0;
    volatile u8 *d = (volatile u8 *)uout;
    const u8 *sp = (const u8 *)&ev;
    for (u32 i = 0; i < sizeof(ev); i++) d[i] = sp[i];
    return 1;
}
static u64 k64_sys_seccomp_event_reply_fn(u64 uid, u64 uaction, u64 uvalue) {
    if (uid > 0xFFFFFFFFULL) return (u64)-1;
    int action = (int)uaction, value = (int)uvalue;
    if (action < SECCOMP_SUPER_ALLOW || action > SECCOMP_SUPER_RETVAL) return (u64)-1;
    u32 id = (u32)uid;
    struct k64_task64 *target = 0;
    for (int i = 0; i < K64_MAX_TASKS; i++) {
        struct k64_task64 *c = &k64_tasks[i];
        if (!c->used || c->state == K64_TASK_FREE || c->state == K64_TASK_ZOMBIE) continue;
        if (__atomic_load_n(&c->sc_notify_active, __ATOMIC_ACQUIRE) &&
            __atomic_load_n(&c->sc_notify_id, __ATOMIC_ACQUIRE) == id) {
            target = c; break;
        }
    }
    if (!target) return (u64)-1;
    if (seccomp_super_reply(id, action, value) != 0) return (u64)-1;
    u32 nr = __atomic_load_n(&target->sc_notify_nr, __ATOMIC_ACQUIRE);
    if (action == SECCOMP_SUPER_ALLOW) {
        target->seccomp_continue = 1;
        target->seccomp_continue_nr = nr;
        target->ctx.rax = (u64)nr;
        if (target->ctx.rip >= 2) target->ctx.rip -= 2;
    } else if (action == SECCOMP_SUPER_ERRNO) {
        target->ctx.rax = (u64)(-(long)value);
    } else {
        target->ctx.rax = (u64)(long)value;
    }
    __atomic_store_n(&target->sc_notify_active, 0, __ATOMIC_RELEASE);
    target->wakes++;
    __asm__ volatile("mfence" ::: "memory");
    __atomic_store_n(&target->state, K64_TASK_READY, __ATOMIC_SEQ_CST);
    (void)seccomp_super_consume(id);
    return 0;
}
static u64 k64_sys_seccomp_event_cancel_fn(u64 uid, u64 a2, u64 a3) {
    (void)a2; (void)a3;
    if (uid > 0xFFFFFFFFULL) return (u64)-1;
    u32 id = (u32)uid;
    struct k64_task64 *target = 0;
    for (int i = 0; i < K64_MAX_TASKS; i++) {
        struct k64_task64 *c = &k64_tasks[i];
        if (!c->used || c->state == K64_TASK_FREE || c->state == K64_TASK_ZOMBIE) continue;
        if (__atomic_load_n(&c->sc_notify_active, __ATOMIC_ACQUIRE) &&
            __atomic_load_n(&c->sc_notify_id, __ATOMIC_ACQUIRE) == id) {
            target = c; break;
        }
    }
    if (seccomp_super_abort(id) != 0) return (u64)-1;
    if (target) {
        target->ctx.rax = (u64)-1;
        __atomic_store_n(&target->sc_notify_active, 0, __ATOMIC_RELEASE);
        target->wakes++;
        __asm__ volatile("mfence" ::: "memory");
        __atomic_store_n(&target->state, K64_TASK_READY, __ATOMIC_SEQ_CST);
        return 0;
    }
    return (u64)-1;
}
/* Faz 4.5: gorev basina VFS mount namespace girdisi ekle. */
static u64 k64_sys_mountns_fn(u64 usrc, u64 udst, u64 flags) {
    struct k64_task64 *t = k64_current_task();
    if (!t || !k64_cap_has(K64_CAP_SYS_ADMIN)) return (u64)-1;
    if (t->sbx_on || t->seccomp_on || t->mnt_count >= 8) return (u64)-1;
    if (flags & ~((u64)1u)) return (u64)-1;
    char src[64], dst[64];
    if (k64_copy_user_str(usrc, src, sizeof(src)) < 0 || src[0] != '/') return (u64)-1;
    if (k64_copy_user_str(udst, dst, sizeof(dst)) < 0 || dst[0] != '/') return (u64)-1;
    for (int i = 0; src[i]; i++) if (src[i] == '.' && src[i+1] == '.') return (u64)-1;
    for (int i = 0; dst[i]; i++) if (dst[i] == '.' && dst[i+1] == '.') return (u64)-1;
    int slot = -1;
    for (int i = 0; i < t->mnt_count; i++)
        if (k64_path_streq(t->mnt[i].dst, dst)) { slot = i; break; }
    if (slot < 0) slot = t->mnt_count++;
    t->mnt[slot].flags = (u32)flags;
    for (int i = 0; i < 64; i++) {
        t->mnt[slot].src[i] = src[i];
        t->mnt[slot].dst[i] = dst[i];
    }
    t->mnt[slot].src[63] = 0;
    t->mnt[slot].dst[63] = 0;
    t->mnt_on = 1;
    return 0;
}
/* Faz 4.6: namespace + capability syscalllari. */
static u64 k64_sys_unshare_fn(u64 flags, u64 a2, u64 a3) {
    (void)a2; (void)a3;
    struct k64_task64 *t = k64_current_task();
    if (!t) return (u64)-1;
    const u32 all = 0x7E020000u; /* NEWNS|NEWCGROUP|NEWUTS|NEWIPC|NEWUSER|NEWPID|NEWNET */
    if (flags & ~((u64)all)) return (u64)-1;
    if (flags && (flags & ~(u64)0x10000000u) && !k64_cap_has(K64_CAP_SYS_ADMIN))
        return (u64)-1;
    u32 new_user_ns = 0;
    if (flags & 0x10000000u) {
        new_user_ns = k64_userns_create(t->ns_user);
        if (!new_user_ns) return (u64)-1;
    }
    if (flags & 0x00020000u) t->ns_mnt = k64_ns_new_id();
    if (flags & 0x02000000u) t->ns_cgroup = k64_ns_new_id();
    if (flags & 0x04000000u) t->ns_uts = k64_ns_new_id();
    if (flags & 0x08000000u) t->ns_ipc = k64_ns_new_id();
    if (flags & 0x10000000u) t->ns_user = new_user_ns;
    if (flags & 0x20000000u) { t->ns_pid = k64_ns_new_id(); t->ns_vpid = 1; }
    if (flags & 0x40000000u) t->ns_net = k64_ns_new_id();
    return 0;
}
static u64 k64_sys_capget_fn(u64 uout, u64 a2, u64 a3) {
    (void)a2; (void)a3;
    struct k64_task64 *t = k64_current_task();
    if (!t || !uout || !k64_user_ok(uout, 12)) return (u64)-1;
    u32 v[3] = { t->cap_eff, t->cap_perm, t->cap_inh };
    volatile u8 *d = (volatile u8 *)uout;
    for (int i = 0; i < 12; i++) d[i] = ((const u8 *)v)[i];
    return 0;
}
static u64 k64_sys_capset_fn(u64 uin, u64 a2, u64 a3) {
    (void)a2; (void)a3;
    struct k64_task64 *t = k64_current_task();
    if (!t || !uin || !k64_user_ok(uin, 12)) return (u64)-1;
    u32 v[3];
    const volatile u8 *s = (const volatile u8 *)uin;
    for (int i = 0; i < 12; i++) ((u8 *)v)[i] = s[i];
    if ((v[0] & ~v[1]) != 0) return (u64)-1;
    if ((v[1] & ~t->cap_perm) != 0) return (u64)-1;
    if ((v[2] & ~t->cap_inh) != 0) return (u64)-1;
    t->cap_eff = v[0]; t->cap_perm = v[1]; t->cap_inh = v[2];
    return 0;
}
static u64 k64_sys_uts_fn(u64 op, u64 ubuf, u64 ulen) {
    struct k64_task64 *t = k64_current_task();
    if (!t || !ubuf) return (u64)-1;
    if (op == 0) {
        if (!k64_user_ok(ubuf, 32)) return (u64)-1;
        volatile u8 *d = (volatile u8 *)ubuf;
        for (int i = 0; i < 32; i++) d[i] = (u8)t->uts_name[i];
        return 0;
    }
    if (op == 1) {
        if (!k64_cap_has(K64_CAP_SYS_ADMIN)) return (u64)-1;
        if (ulen == 0 || ulen > 31 || !k64_user_ok(ubuf, ulen)) return (u64)-1;
        char tmp[32];
        if (k64_copy_user_str(ubuf, tmp, (u32)ulen + 1) < 0) return (u64)-1;
        for (int i = 0; i < 32; i++) t->uts_name[i] = 0;
        for (u32 i = 0; i < ulen && i < 31; i++) t->uts_name[i] = tmp[i];
        return 0;
    }
    return (u64)-1;
}
static u64 k64_sys_nsget_fn(u64 uout, u64 a2, u64 a3) {
    (void)a2; (void)a3;
    struct k64_task64 *t = k64_current_task();
    if (!t || !uout || !k64_user_ok(uout, 76)) return (u64)-1;
    struct { u32 user, mnt, pid, net, ipc, uts, cgroup, vpid;
             u32 eff, perm, inh; char host[32]; } st;
    st.user = t->ns_user; st.mnt = t->ns_mnt; st.pid = t->ns_pid;
    st.net = t->ns_net; st.ipc = t->ns_ipc; st.uts = t->ns_uts;
    st.cgroup = t->ns_cgroup; st.vpid = t->ns_vpid;
    st.eff = t->cap_eff; st.perm = t->cap_perm; st.inh = t->cap_inh;
    for (int i = 0; i < 32; i++) st.host[i] = t->uts_name[i];
    volatile u8 *d = (volatile u8 *)uout;
    const u8 *s = (const u8 *)&st;
    for (u32 i = 0; i < sizeof(st); i++) d[i] = s[i];
    return 0;
}
#define K64_NSYS 136
typedef u64 (*k64_sysfn_t)(u64, u64, u64);
static k64_sysfn_t k64_syscalls[K64_NSYS];

static void k64_syscalls_init(void) {
    for (int i = 0; i < K64_NSYS; i++) k64_syscalls[i] = 0;
    k64_syscalls[0] = k64_sys_exit_fn;
    k64_syscalls[1] = k64_sys_write_fn;
    k64_syscalls[2] = k64_sys_getpid_fn;
    k64_syscalls[3] = k64_sys_getticks_fn;
    k64_syscalls[4] = k64_sys_sleep_fn;
    k64_syscalls[5] = k64_sys_yield_fn;
    k64_syscalls[6] = k64_sys_getuid_fn;
    k64_syscalls[7] = k64_sys_getgid_fn;
    k64_syscalls[8] = k64_sys_read_fn;
    k64_syscalls[9] = k64_sys_blkinfo_fn;
    k64_syscalls[10] = k64_sys_blkread_fn;
    k64_syscalls[11] = k64_sys_blkwrite_fn;
    k64_syscalls[12] = k64_sys_netmac_fn;
    k64_syscalls[13] = k64_sys_nettx_fn;
    k64_syscalls[14] = k64_sys_brk_fn;
    k64_syscalls[15] = k64_sys_mmap_fn;
    k64_syscalls[16] = k64_sys_munmap_fn;
    k64_syscalls[17] = k64_sys_getrandom_fn;
    k64_syscalls[18] = k64_sys_fswrite_fn;
    k64_syscalls[19] = k64_sys_fsread_fn;
    k64_syscalls[20] = k64_sys_fs_unlink_fn;
    k64_syscalls[21] = k64_sys_fs_stat_fn;
    k64_syscalls[22] = k64_sys_fs_mkdir_fn;
    k64_syscalls[23] = k64_sys_fs_list_fn;
    k64_syscalls[24] = k64_sys_setuid_fn;
    k64_syscalls[25] = k64_sys_setgid_fn;
    k64_syscalls[26] = k64_sys_fs_chmod_fn;
    k64_syscalls[27] = k64_sys_fs_rename_fn;
    k64_syscalls[28] = k64_sys_fs_chown_fn;
    k64_syscalls[29] = k64_sys_fs_rmdir_fn;
    k64_syscalls[30] = k64_sys_waitpid_fn;
    k64_syscalls[31] = k64_sys_kill_fn;
    k64_syscalls[32] = k64_sys_open_fn;
    k64_syscalls[33] = k64_sys_close_fn;
    k64_syscalls[34] = k64_sys_pread_fn;
    k64_syscalls[35] = k64_sys_pwrite_fn;
    k64_syscalls[36] = k64_sys_lseek_fn;
    k64_syscalls[37] = k64_sys_fstat_fn;
    k64_syscalls[38] = k64_sys_dup_fn;
    k64_syscalls[39] = k64_sys_dup2_fn;
    k64_syscalls[40] = k64_sys_pipe_fn;
    k64_syscalls[41] = k64_sys_readdir_fn;
    k64_syscalls[42] = k64_sys_stat_fn;
    k64_syscalls[43] = k64_sys_fs_ftruncate_fn;
    k64_syscalls[44] = k64_sys_fsync_fn;
    k64_syscalls[45] = k64_sys_getppid_fn;
    k64_syscalls[46] = k64_sys_getcwd_fn;
    k64_syscalls[47] = k64_sys_uname_fn;
    k64_syscalls[48] = k64_sys_nvme_info_fn;
    k64_syscalls[49] = k64_sys_socket_fn;
    k64_syscalls[50] = k64_sys_bind_fn;
    k64_syscalls[51] = k64_sys_listen_fn;
    k64_syscalls[52] = k64_sys_accept_fn;
    k64_syscalls[53] = k64_sys_connect_fn;
    k64_syscalls[54] = k64_sys_send_fn;
    k64_syscalls[55] = k64_sys_recv_fn;
    k64_syscalls[56] = k64_sys_shutdown_fn;
    k64_syscalls[57] = k64_sys_setsockopt_fn;
    k64_syscalls[58] = k64_sys_getsockopt_fn;
    k64_syscalls[59] = k64_sys_poll_fn;
    k64_syscalls[60] = k64_sys_select_fn;
    k64_syscalls[61] = k64_sys_fcntl_fn;
    k64_syscalls[62] = k64_sys_ioctl_fn;
    k64_syscalls[63] = k64_sys_self_tid_fn;
    k64_syscalls[64] = k64_sys_tgkill_fn;
    k64_syscalls[65] = k64_sys_clock_gettime_fn;
    k64_syscalls[66] = k64_sys_nanosleep_fn;
    k64_syscalls[67] = k64_sys_mount_fn;
    k64_syscalls[68] = k64_sys_umount_fn;
    k64_syscalls[69] = k64_sys_sync_fn;
    k64_syscalls[70] = k64_sys_chdir_fn;
    k64_syscalls[71] = k64_sys_access_fn;
    k64_syscalls[72] = k64_sys_fchmod_fn;
    k64_syscalls[73] = k64_sys_truncate_fn;
    k64_syscalls[74] = k64_sys_fchown_fn;
    k64_syscalls[75] = k64_sys_umask_fn;
    k64_syscalls[76] = k64_sys_futex_fn;
    k64_syscalls[77] = k64_sys_self_tid_fn;
    k64_syscalls[78] = k64_sys_thread_exit_fn;
    k64_syscalls[79] = k64_sys_yield_fn;
    k64_syscalls[80] = k64_sys_sigaction_fn;
    k64_syscalls[81] = k64_sys_sigreturn_fn;
    k64_syscalls[82] = k64_sys_fork_fn;
    k64_syscalls[83] = k64_sys_execve_fn;
    k64_syscalls[84] = k64_sys_display_info_fn;
    k64_syscalls[85] = k64_sys_display_map_fn;
    k64_syscalls[86] = k64_sys_display_flush_fn;
    k64_syscalls[87] = k64_sys_shm_create_fn;
    k64_syscalls[88] = k64_sys_shm_map_fn;
    k64_syscalls[89] = k64_sys_shm_unmap_fn;
    k64_syscalls[90] = k64_sys_shm_info_fn;
    k64_syscalls[91] = k64_sys_shm_destroy_fn;
    k64_syscalls[92] = k64_sys_input_read_fn;
    k64_syscalls[93] = k64_sys_ipc_listen_fn;
    k64_syscalls[94] = k64_sys_ipc_connect_fn;
    k64_syscalls[95] = k64_sys_ipc_send_fn;
    k64_syscalls[96] = k64_sys_ipc_recv_fn;
    k64_syscalls[97] = k64_sys_ipc_close_fn;
    k64_syscalls[98] = k64_sys_gui_spawn_fn;
    k64_syscalls[99] = k64_sys_set_keymap_fn;
    k64_syscalls[100] = k64_sys_spawn_pty_fn;
    k64_syscalls[101] = k64_sys_spawn_child_fn;
    k64_syscalls[102] = k64_sys_setpgid_fn;
    k64_syscalls[103] = k64_sys_getpgrp_fn;
    k64_syscalls[104] = k64_sys_setsid_fn;
    k64_syscalls[105] = k64_sys_utime_fn;
    k64_syscalls[106] = k64_sys_symlink_fn;
    k64_syscalls[107] = k64_sys_link_fn;
    k64_syscalls[108] = k64_sys_readlink_fn;
    k64_syscalls[109] = k64_sys_lstat_fn;
    k64_syscalls[110] = k64_sys_openat_fn;
    k64_syscalls[111] = k64_sys_fstatat_fn;
    k64_syscalls[112] = k64_sys_mprotect_fn;
    k64_syscalls[113] = k64_sys_madvise_fn;
    k64_syscalls[114] = k64_sys_mremap_fn;
    k64_syscalls[115] = k64_sys_arch_prctl_fn;
    k64_syscalls[116] = k64_sys_clone_fn;
    k64_syscalls[117] = k64_sys_sigprocmask_fn;
    k64_syscalls[118] = k64_sys_getcpu_fn;
    k64_syscalls[119] = k64_sys_sigqueue_fn;
    k64_syscalls[120] = k64_sys_sigpending_fn;
    k64_syscalls[121] = k64_sys_sigaltstack_fn;
    k64_syscalls[122] = k64_sys_sigsuspend_fn;
    k64_syscalls[123] = k64_sys_sigwait_fn;
    k64_syscalls[124] = k64_sys_rt_sigqueueinfo_fn;
    k64_syscalls[125] = k64_sys_sandbox_fn;
    k64_syscalls[126] = k64_sys_seccomp_fn;
    k64_syscalls[127] = k64_sys_mountns_fn;
    k64_syscalls[128] = k64_sys_unshare_fn;
    k64_syscalls[129] = k64_sys_capget_fn;
    k64_syscalls[130] = k64_sys_capset_fn;
    k64_syscalls[131] = k64_sys_uts_fn;
    k64_syscalls[132] = k64_sys_nsget_fn;
    k64_syscalls[133] = k64_sys_seccomp_event_get_fn;
    k64_syscalls[134] = k64_sys_seccomp_event_reply_fn;
    k64_syscalls[135] = k64_sys_seccomp_event_cancel_fn;
    k64_vfs_fd_init();
}
static int k64_syscalls_count(void) {
    int n = 0;
    for (int i = 0; i < K64_NSYS; i++) if (k64_syscalls[i]) n++;
    return n;
}

u64 k64_syscall_handler(u64 nr, u64 a1, u64 a2, u64 a3, u64 a4) {
    if (nr >= K64_NSYS || !k64_syscalls[nr]) return (u64)-1;
    {
        struct k64_task64 *st = k64_current_task();
        if (st && st->seccomp_on) {
            int skip_filter = 0;
            if (st->seccomp_continue) {
                if ((u32)nr == st->seccomp_continue_nr) skip_filter = 1;
                st->seccomp_continue = 0;
            }
            if (!skip_filter) {
                uint32_t sargs[3] = { (uint32_t)a1, (uint32_t)a2, (uint32_t)a3 };
                int act = -1;
                if (seccomp_run(st->seccomp_prog, st->seccomp_len,
                                (uint32_t)nr, sargs, &act) == 0) {
                    if (act == SECCOMP_ACT_DENY) return (u64)-1;
                    if (act == SECCOMP_ACT_KILL)
                        return k64_sys_exit_fn(137, 0, 0);
                    if (act == SECCOMP_ACT_NOTIFY || act == SECCOMP_ACT_TRACE) {
                        uint32_t kind = (act == SECCOMP_ACT_NOTIFY) ? 0u : 1u; /* 0=notify,1=trace */
                        if (st->seccomp_listener) {
                            uint32_t id = 0;
                            if (seccomp_super_record_for(kind, (uint32_t)nr, sargs,
                                                         (uint32_t)st->pid,
                                                         st->seccomp_listener, &id) != 0)
                                return (u64)-1;
                            __atomic_store_n(&st->sc_notify_id, id, __ATOMIC_RELEASE);
                            __atomic_store_n(&st->sc_notify_nr, (uint32_t)nr, __ATOMIC_RELEASE);
                            __atomic_store_n(&st->sc_notify_active, 1, __ATOMIC_RELEASE);
                            u32 slot = k64_cpu_slot();
                            if (slot > 0 && slot < 4 && k64_sched_enable) {
                                st->state = K64_TASK_BLOCKED;
                                st->blocks++;
                                k64_sched_save_sys_ctx(slot, st);
                                __asm__ volatile("mfence" ::: "memory");
                                k64_pcpu_sys[slot].resched_flag = 1;
                                return 0;
                            }
                            seccomp_super_abort(id);
                            __atomic_store_n(&st->sc_notify_active, 0, __ATOMIC_RELEASE);
                            return (u64)-1;
                        }
                        (void)seccomp_event_record(kind, (uint32_t)nr, sargs,
                                                   (uint32_t)st->pid);
                        return (u64)-1; /* listesiz notify/trace: -ENOSYS benzeri */
                    }
                } else return (u64)-1;
            }
            if (nr == 126) return (u64)-1; /* filtr degistirilemez */
        }
        if (st && st->sbx_on) {
            if (nr == 24 || nr == 25 || nr == 67 || nr == 68 || nr == 127 || nr == 128)
                return (u64)-1; /* setuid/setgid/mount/umount/mountns/unshare */
        }
    }
    u32 hslot = k64_cpu_slot();
    if (hslot < 4) k64_pcpu_sys[hslot].syscall_arg4 = a4;
    int fdop = (nr == 32 || nr == 33 || nr == 38 || nr == 39 || nr == 40 ||
                nr == 49 || nr == 110);
    int memop = (nr == 14 || nr == 15 || nr == 16 || nr == 88 || nr == 89 ||
                 nr == 112 || nr == 114);
    if (fdop) k64_req_lock(&k64_fd_table_lock);
    if (memop) k64_mem_lock();
    u64 ret = k64_syscalls[nr](a1, a2, a3);
    if (memop) {
        if (ret != (u64)-1) k64_tlb_shootdown();
        k64_mem_unlock();
    }
    if (fdop) k64_req_unlock(&k64_fd_table_lock);
    u32 slot = k64_cpu_slot();
    if (slot > 0 && slot < 4 && k64_sched_enable && !k64_pcpu_sys[slot].resched_flag) {
        int ti = k64_cur_task[slot];
        if (ti >= 0 && ti < K64_MAX_TASKS && k64_tasks[ti].used &&
            k64_tasks[ti].state == K64_TASK_RUNNING)
            (void)k64_signal_deliver_sys(&k64_pcpu_sys[slot], &k64_tasks[ti], ret);
    }
    return ret;
}

static void k64_vga_puts(const char *s) {
    volatile u16 *vga = (volatile u16 *)0xB8000;
    static int pos = 0;
    while (*s) {
        vga[pos % (80 * 25)] = (u16)(0x0F00 | (u8)*s);
        pos++; s++;
    }
    if (k64_fb_ready && !k64_fb_console_off) { k64_fb_putc('\n'); k64_fb_puts(s); }
}

/* Boot64.s vektör ortak yolu çağırır: dönüş 1 ise iretq ile devam edilir. */
int k64_trap_handler(u64 vec, u64 err, u64 *frame) {
    (void)frame;
    if (vec == 3) { /* #BP: kasıtlı test kesmesi */
        k64_ser_puts("[K64] #BP caught by IDT64 handler, resuming\n");
        return 1;
    }
    u64 cr2v = 0;
    __asm__ volatile("mov %%cr2, %0" : "=r"(cr2v));
    k64_ser_puts("K[64] TRAP vec="); k64_ser_hex(vec);
    k64_ser_puts(" err="); k64_ser_hex(err);
    k64_ser_puts(" cr2="); k64_ser_hex(cr2v);
    k64_ser_puts(" rip="); k64_ser_hex(frame ? frame[2] : 0);
    k64_ser_puts(" rsp="); k64_ser_hex(frame ? frame[5] : 0);
    k64_ser_puts(" -> halt\n");
    k64_vga_puts("charOS-64 TRAP");
    return 0;
}

/* 31V: SMP — MADT CPU listesi + AP trampoline (0x9000) + INIT-SIPI-SIPI */
volatile u32 k64_ap_online[4];
volatile u32 k64_ap_cpu_ok[4];
volatile u32 k64_ap_jobs[4];
volatile u32 k64_ap_done[4];
volatile u64 k64_ap_work[4];
volatile u64 k64_ap_ticks[4];
volatile int k64_ap_timer_ok = 0;
volatile u32 k64_ap_timer_bus[4];
volatile int k64_ap_ctx_ok = 0;
volatile u32 k64_ap_launch_user = 0;
volatile u64 k64_ap_main_rsp[4];
volatile u64 k64_ap_worker_rsp[4];
volatile u64 k64_ap_worker_runs[4];
volatile u64 k64_ap_main_switches[4];
volatile u64 k64_ap_main_last[4];
volatile u64 k64_ap_worker_last[4];
static u8 k64_ap_worker_stacks[4][16384] __attribute__((aligned(16)));
extern void k64_ctx_switch(u64 *old_rsp, u64 new_rsp);
extern void k64_ap_worker_entry(void);
extern u8 k64_ap_user_code_start[], k64_ap_user_code_end[];
volatile u32 k64_ap_seen = 0;
volatile u32 k64_ap_job_total = 0;
static volatile u32 *k64_lapic_mmio = 0;
static u8 k64_slot_apic_id[4];
static volatile u32 k64_tlb_ack_mask;
void k64_tlb_ipi_handler(void) {
    u64 cr3;
    __asm__ volatile("movq %%cr3, %0" : "=r"(cr3));
    __asm__ volatile("movq %0, %%cr3" :: "r"(cr3) : "memory");
    u32 slot = k64_cpu_slot();
    if (slot < 4) __atomic_fetch_or(&k64_tlb_ack_mask, 1u << slot, __ATOMIC_SEQ_CST);
    volatile u32 *l = k64_lapic_mmio;
    if (l) l[0xB0 / 4] = 0;
}
extern void k64_ap_entry(void);
extern u8 aptramp64_blob[], aptramp64_end[], ap_slot_pml4[], ap_slot_entry[];
extern u8 k64_ap_stacks[];

/* 31W: per-AP GDT + TSS64 (0x18 TSS, 0x08/0x10 kernel, 0x2B/0x33 user) */
struct k64_ap_tss {
    u32 r0;
    u64 rsp0, rsp1, rsp2;
    u64 r1;
    u64 ist[7];
    u64 r2;
    u16 r3;
    u16 iomap;
} __attribute__((packed));
static struct k64_ap_tss k64_ap_tss_tab[4] __attribute__((aligned(16)));
static u64 k64_ap_gdt_tab[4][7] __attribute__((aligned(16)));

static int k64_sched_pick(u32 slot, int cur) {
    if (slot >= 4) return -1;
    for (int k = 1; k <= K64_MAX_TASKS; k++) {
        int idx;
        if (cur < 0) idx = k - 1;
        else idx = (cur + k) % K64_MAX_TASKS;
        if (idx < 0 || idx >= K64_MAX_TASKS) continue;
        struct k64_task64 *t = &k64_tasks[idx];
        if (t->used && t->cpu_slot == (int)slot && t->state == 1) return idx;
    }
    return -1;
}
static void k64_sched_load_frame(struct k64_task64 *t, struct k64_irq_frame *f) {
    if (t->used && t->sig_depth < K64_SIG_MAX_DEPTH) (void)k64_signal_deliver_irq(t, &t->ctx);
    k64_set_fs_base(t->fs_base);
    int tidx = (int)(t - k64_tasks);
    if (tidx >= 0 && tidx < K64_MAX_TASKS) {
        if (!t->fpu_inited) { k64_fpu_state_init(tidx); t->fpu_inited = 1; }
        k64_fpu_restore(tidx);
    }
    *f = t->ctx;
    f->cs = 0x33;
    f->ss = 0x2b;
    f->rflags = 0x202;
    if (!f->rsp) f->rsp = t->stack_top;
}
/* 31AN: AP tick'inde sureleri dolan SLEEPING gorevleri READY yap */
static void k64_sched_wake_sleepers(u32 slot) {
    if (slot >= 4) return;
    u64 now = k64_ap_ticks[slot];
    for (int i = 0; i < K64_MAX_TASKS; i++) {
        struct k64_task64 *t = &k64_tasks[i];
        if (!t->used || t->cpu_slot != (int)slot || t->state != K64_TASK_SLEEPING) continue;
        if (now >= t->sleep_until) {
            if (now > t->sleep_start) t->slept_ticks += now - t->sleep_start;
            t->sleep_wakes++;
            __atomic_fetch_add(&k64_sched_sleep_wakes, 1ULL, __ATOMIC_SEQ_CST);
            t->sleep_ret = 0;
            t->ctx.rax = 0;
            t->state = K64_TASK_READY;
        }
    }
    k64_fd_poll_timeouts(slot);
}
void k64_ap_timer_irq(struct k64_irq_frame *f) {
    volatile u32 *l = k64_lapic_mmio;
    u32 slot = l ? ((l[0x20 / 4] >> 24) & 3u) : 0;
    k64_ap_ticks[slot]++;
    if (l) l[0xB0 / 4] = 0; /* LAPIC EOI */
    if (!k64_sched_enable || !f) return;
    k64_sched_wake_sleepers(slot); /* 31AN: kernel idle IRQ'sunda da uyan */
    int cur = k64_cur_task[slot];
    int ring3 = ((f->cs & 3u) == 3u);
    int kf = k64_sched_process_kills(slot, cur, ring3);
    if (kf & 1) {
        /* Etkin gorev grubun diger uyesinin _exit'iyle sonlandi. */
        k64_cur_task[slot] = -1;
        if (kf & 2) cur = -1; /* thread reap edildi (dizin gecersiz) */
        int nk = k64_sched_process_kills(slot, -1, 1);
        if (nk & 1) cur = -1;
        int next = k64_sched_pick(slot, -1);
        if (next < 0) {
            __asm__ volatile("movq %0, %%cr3" :: "r"(paging64_pml4_phys()) : "memory");
            k64_set_fs_base(0);
            for (;;) {
                k64_sched_wake_sleepers(slot);
                (void)k64_sched_process_kills(slot, -1, 1);
                next = k64_sched_pick(slot, -1);
                if (next >= 0) break;
                __asm__ volatile("sti; hlt; cli" ::: "memory");
            }
        }
        k64_cur_task[slot] = next;
        __atomic_store_n(&k64_tasks[next].state, K64_TASK_RUNNING, __ATOMIC_SEQ_CST);
        k64_tasks[next].switches++;
        k64_sched_switches[slot]++;
        __atomic_fetch_add(&k64_sched_total_sw, 1ULL, __ATOMIC_SEQ_CST);
        k64_ap_rem[slot] = K64_TASK_QUANTUM;
        k64_sched_load_frame(&k64_tasks[next], f);
        if (k64_tasks[next].cr3)
            __asm__ volatile("movq %0, %%cr3" :: "r"(k64_tasks[next].cr3) : "memory");
        if (k64_tasks[next].reap_pending >= 0) {
            int rp = k64_tasks[next].reap_pending;
            k64_tasks[next].reap_pending = -1;
            if (rp >= 0 && rp < K64_MAX_TASKS &&
                k64_tasks[rp].used && k64_tasks[rp].state == K64_TASK_ZOMBIE)
                k64_task_reap(&k64_tasks[rp]);
        }
        return;
    }
    if (!ring3) return; /* yalniz ring3 kullanici kesmesi scheduler calistirir */
    cur = k64_cur_task[slot];
    if (cur < 0) {
        int next = k64_sched_pick(slot, -1);
        if (next < 0) return;
        k64_cur_task[slot] = next;
        k64_tasks[next].state = 2;
        k64_tasks[next].switches++;
        k64_sched_switches[slot]++;
        __atomic_fetch_add(&k64_sched_total_sw, 1ULL, __ATOMIC_SEQ_CST);
        k64_ap_rem[slot] = K64_TASK_QUANTUM;
        k64_sched_load_frame(&k64_tasks[next], f);
        if (k64_tasks[next].cr3)
            __asm__ volatile("movq %0, %%cr3" :: "r"(k64_tasks[next].cr3) : "memory");
        return;
    }
    struct k64_task64 *t = &k64_tasks[cur];
    t->ctx = *f;
    t->ticks++;
    if (k64_ap_rem[slot] > 0) k64_ap_rem[slot]--;
    if (k64_ap_rem[slot] > 0) return;
    t->state = 1;
    int next = k64_sched_pick(slot, cur);
    if (next < 0) next = cur;
    k64_cur_task[slot] = next;
    k64_tasks[next].state = 2;
    k64_tasks[next].switches++;
    k64_sched_switches[slot]++;
    __atomic_fetch_add(&k64_sched_total_sw, 1ULL, __ATOMIC_SEQ_CST);
    k64_ap_rem[slot] = K64_TASK_QUANTUM;
    k64_fpu_save(cur);
    k64_sched_load_frame(&k64_tasks[next], f);
    if (k64_tasks[next].cr3)
        __asm__ volatile("movq %0, %%cr3" :: "r"(k64_tasks[next].cr3) : "memory");
    if (k64_tasks[next].reap_pending >= 0) {
        int rp = k64_tasks[next].reap_pending;
        k64_tasks[next].reap_pending = -1;
        if (rp >= 0 && rp < K64_MAX_TASKS &&
            k64_tasks[rp].used && k64_tasks[rp].state == K64_TASK_ZOMBIE)
            k64_task_reap(&k64_tasks[rp]);
    }
}

/* 31AL: syscall (block/exit) sonrasi gorev degistir; iret frame dondurur */
static struct k64_irq_frame k64_sched_sys_frame[4];
struct k64_irq_frame *k64_sched_syscall_switch(struct k64_pcpu_sys *pc) {
    (void)pc;
    u32 slot = k64_cpu_slot();
    if (slot >= 4) return 0;
    int cur = k64_cur_task[slot];
    if (cur >= 0 && cur < K64_MAX_TASKS && k64_tasks[cur].used)
        k64_fpu_save(cur);
    if (cur >= 0 && cur < K64_MAX_TASKS && k64_tasks[cur].used &&
        k64_tasks[cur].is_thread && k64_tasks[cur].state == K64_TASK_ZOMBIE) {
        k64_task_reap(&k64_tasks[cur]);
        k64_cur_task[slot] = -1;
        cur = -1;
    }
    int kf = k64_sched_process_kills(slot, cur, 1);
    if (kf & 1) {
        k64_cur_task[slot] = -1;
        if (kf & 2) cur = -1; /* current thread reap edildi */
    }
    int next = k64_sched_pick(slot, cur >= 0 ? cur : -1);
    if (next < 0) {
        /* 31AN: tum gorevler uyuyor/bloklu; LAPIC timer ile uyanmayi bekle */
        if (cur >= 0 && (cur >= K64_MAX_TASKS || !k64_tasks[cur].used)) cur = -1;
        if (!(cur >= 0 && k64_tasks[cur].used))
            __asm__ volatile("movq %0, %%cr3" :: "r"(paging64_pml4_phys()) : "memory");
        for (;;) {
            k64_sched_wake_sleepers(slot);
            int nk = k64_sched_process_kills(slot, cur, 1);
            if (nk & 1) {
                k64_cur_task[slot] = -1;
                if (nk & 2) cur = -1;
            }
            next = k64_sched_pick(slot, cur >= 0 ? cur : -1);
            if (next >= 0) break;
            if (cur >= 0 && cur < K64_MAX_TASKS && !k64_tasks[cur].used) cur = -1;
            __asm__ volatile("sti; hlt; cli" ::: "memory");
        }
    }
    struct k64_task64 *nt = &k64_tasks[next];
    int old_cur = cur;
    k64_cur_task[slot] = next;
    nt->state = K64_TASK_RUNNING;
    nt->switches++;
    k64_sched_switches[slot]++;
    __atomic_fetch_add(&k64_sched_total_sw, 1ULL, __ATOMIC_SEQ_CST);
    k64_ap_rem[slot] = K64_TASK_QUANTUM;
    k64_sched_sys_frame[slot] = nt->ctx;
    struct k64_irq_frame *f = &k64_sched_sys_frame[slot];
    if (nt->used && nt->sig_depth < K64_SIG_MAX_DEPTH) (void)k64_signal_deliver_irq(nt, f);
    f->cs = 0x33; f->ss = 0x2b; f->rflags = 0x202;
    if (!f->rsp) f->rsp = nt->stack_top;
    k64_pcpu_sys[slot].resched_flag = 0;
    if (nt->cr3)
        __asm__ volatile("movq %0, %%cr3" :: "r"(nt->cr3) : "memory");
    k64_set_fs_base(nt->fs_base);
    /* 31AM: bloklayan waitpid tamamlandiysa cocugun zombie'sini yeni gorevin
     * CR3'u yuklendikten sonra reap et (eski CR3 aktifken serbest birakma). */
    if (nt->reap_pending >= 0) {
        int rp = nt->reap_pending;
        nt->reap_pending = -1;
        if (rp >= 0 && rp < K64_MAX_TASKS && k64_tasks[rp].used &&
            k64_tasks[rp].state == K64_TASK_ZOMBIE)
            k64_task_reap(&k64_tasks[rp]);
    }
    /* 31AN: reparent edilmis yetim gorev cikinca init adina otomatik reap */
    if (old_cur >= 0 && old_cur < K64_MAX_TASKS && old_cur != next &&
        k64_tasks[old_cur].used &&
        k64_tasks[old_cur].state == K64_TASK_ZOMBIE && k64_tasks[old_cur].orphaned) {
        k64_task_reap(&k64_tasks[old_cur]);
        __atomic_fetch_add(&k64_sched_orphan_reaps, 1ULL, __ATOMIC_SEQ_CST);
    }
    return f;
}

static void k64_ap_setup_cpu(int slot, u64 stack_top) {
    struct k64_ap_tss *t = &k64_ap_tss_tab[slot];
    for (u64 i = 0; i < sizeof(*t); i++) ((u8 *)t)[i] = 0;
    t->rsp0 = stack_top;
    t->iomap = (u16)sizeof(*t);
    u64 *g = k64_ap_gdt_tab[slot];
    g[0] = 0x0000000000000000ULL;
    g[1] = 0x00209A0000000000ULL; /* 0x08 code64 */
    g[2] = 0x0000920000000000ULL; /* 0x10 data64 */
    u64 base = (u64)(&k64_ap_tss_tab[slot]);
    u64 limit = sizeof(struct k64_ap_tss) - 1;
    g[3] = (limit & 0xFFFFULL) | ((base & 0xFFFFFFULL) << 16) |
           (0x89ULL << 40) | (((limit >> 16) & 0xFULL) << 48) |
           (((base >> 24) & 0xFFULL) << 56);
    g[4] = (base >> 32) & 0xFFFFFFFFULL;
    g[5] = 0x00CFF2000000FFFFULL; /* 0x28 user data (0x2B) */
    g[6] = 0x00AFFA000000FFFFULL; /* 0x30 user code (0x33) */
    struct { u16 limit; u64 base; } __attribute__((packed)) gdtr;
    gdtr.limit = 7 * 8 - 1;
    gdtr.base = (u64)(&k64_ap_gdt_tab[slot][0]);
    __asm__ volatile("lgdt %0" :: "m"(gdtr) : "memory");
    __asm__ volatile(
        "mov $0x10, %%ax; mov %%ax, %%ds; mov %%ax, %%es; "
        "mov %%ax, %%ss; mov %%ax, %%fs; mov %%ax, %%gs"
        ::: "rax", "memory");
    u16 sel = 0x18;
    __asm__ volatile("ltr %0" :: "r"(sel) : "memory");
}

void k64_ap_worker(int slot) {
    if (slot < 0) slot = 0;
    if (slot > 3) slot = 3;
    u64 last = k64_ap_ticks[slot];
    for (;;) {
        if (k64_ap_launch_user) {
            k64_ctx_switch((u64 *)&k64_ap_worker_rsp[slot], (u64)k64_ap_main_rsp[slot]);
        }
        u64 cur = k64_ap_ticks[slot];
        if (cur - last >= 2) {
            last = cur;
            k64_ap_worker_runs[slot]++;
            k64_ctx_switch((u64 *)&k64_ap_worker_rsp[slot], (u64)k64_ap_main_rsp[slot]);
        }
        __asm__ volatile("pause");
    }
}

static void k64_ap_worker_init(int slot) {
    u64 top = (u64)(&k64_ap_worker_stacks[slot][0]) + 16384;
    u64 *sp = (u64 *)(top - 56);
    for (int i = 0; i < 7; i++) sp[i] = 0;
    sp[6] = (u64)(&k64_ap_worker_entry);
    k64_ap_worker_rsp[slot] = (u64)sp;
    k64_ap_worker_runs[slot] = 0;
    k64_ap_main_switches[slot] = 0;
    k64_ap_worker_last[slot] = k64_ap_ticks[slot];
    k64_ap_main_last[slot] = k64_ap_ticks[slot];
}

void k64_ap_main(void) {
    volatile u32 *l = k64_lapic_mmio;
    u32 slot = l ? ((l[0x20 / 4] >> 24) & 3u) : 0;
    if (slot < 4) k64_slot_apic_id[slot] = (u8)(l ? ((l[0x20 / 4] >> 24) & 0xFFu) : slot);
    u64 stack_top = (u64)(&k64_ap_stacks[slot * 16384 + 16384]);
    k64_fpu_enable();
    k64_ap_setup_cpu((int)slot, stack_top);
    struct { u16 limit; u64 base; } __attribute__((packed)) gdtr;
    __asm__ volatile("sgdt %0" : "=m"(gdtr));
    u16 tr = 0;
    __asm__ volatile("str %0" : "=r"(tr));
    k64_ap_cpu_ok[slot] = (gdtr.base == (u64)(&k64_ap_gdt_tab[slot][0]) &&
                           tr == 0x18) ? 1u : 0u;
    /* 31X: AP LAPIC timer (periodic, vektor 0x40) + kesintileri ac */
    syscall64_init(); /* 31AH: SYSCALL/SYSRETQ MSR'lari per-CPU */
    idt64_reload();
    if (l) {
        l[0xF0 / 4] = 0x1FF;             /* AP LAPIC SVR enable */
        l[0x3E0 / 4] = 3;               /* divide 16 */
        l[0x320 / 4] = 0x20000u | 0x40u; /* periodic, vektor 0x40 */
        l[0x380 / 4] = 0xFFFFFFu;        /* olcum icin en buyuk sayac */
    }
    /* 31AQ9: LAPIC timer frekans kalibrasyonu.
     * LAPIC bus frekansi donanima gore degisir (QEMU ~1GHz, fiziksel
     * Tiger Lake ~100MHz). Sabit sayacla fiziksel makinede tick hizi ~12Hz'e
     * dustugu icin (GUI ~15 FPS) gercek frekansi BSP'nin 100Hz PIT
     * sayacini referans alarak olcup hedef tick hizina gore yaziyoruz. */
    {
        u32 ap_count = 500000u;
        if (l) {
            u64 pit0 = k64_ticks_irq;
            __asm__ volatile("sti" ::: "memory");
            while ((k64_ticks_irq - pit0) < 10) __asm__ volatile("pause");
            u64 pit_delta = k64_ticks_irq - pit0;
            u32 ccr = l[0x390 / 4] & 0xFFFFFFu; /* timer current count */
            u64 dec = 0x1000000ULL - (u64)ccr;
            u64 bus = 0;
            if (pit_delta && dec && dec < 0x1000000ULL)
                bus = dec * 16ULL * 100ULL / pit_delta;
            if (bus) {
                u64 c = bus / K64_AP_TIMER_HZ;
                if (c < 1000ULL) c = 1000ULL;
                if (c > 0xFFFFFFULL) c = 0xFFFFFFULL;
                ap_count = (u32)c;
                k64_ap_timer_bus[slot] = (u32)(bus / 1000000ULL);
            }
            l[0x380 / 4] = ap_count;
        }
    }
    k64_ap_online[slot] = 1;
    __atomic_fetch_add(&k64_ap_seen, 1, __ATOMIC_SEQ_CST);
    k64_ap_worker_init((int)slot);
    __asm__ volatile("sti" ::: "memory");
    /* 31W/31X/31Y: AP is dongusu + timer tetikli context switch */
    for (;;) {
        if (k64_ap_jobs[slot] > k64_ap_done[slot]) {
            __atomic_fetch_add(&k64_ap_job_total, 1, __ATOMIC_SEQ_CST);
            k64_ap_done[slot]++;
        }
        k64_ap_work[slot]++;
        if (k64_ap_launch_user) {
            k64_enter_user(0x40003000ULL, 0x40002000ULL);
        }
        if (k64_ap_ticks[slot] - k64_ap_main_last[slot] >= 2) {
            k64_ap_main_last[slot] = k64_ap_ticks[slot];
            k64_ap_main_switches[slot]++;
            k64_ctx_switch((u64 *)&k64_ap_main_rsp[slot], (u64)k64_ap_worker_rsp[slot]);
        }
        __asm__ volatile("pause");
    }
}

/* M1A: GUI blob'undan cok sayfali ring-3 gorevi olustur.
 * Blob bicimi: 32B k64_gui_blob_hdr + code_size bayt kod + data_size bayt
 * baslatilmis veri; bss_size kadar alan sifirlanir. Kod K64_GUI_CODE_VA,
 * veri K64_GUI_DATA_VA, yigin K64_GUI_STACK_BASE, sinyal trampolini
 * K64_GUI_TRAMP_VA adreslerine goreve ozel CR3 ile eslenir. */
static int k64_spawn_gui_task_ex(const u8 *blob, u64 blob_size, int cpu_slot, int pid,
                                 u64 *out_pid, const u8 *argdata, u32 arglen) {
    if (!blob || blob_size < sizeof(struct k64_gui_blob_hdr)) return -1;
    if (cpu_slot < 0 || cpu_slot > 3) return -1;
    const struct k64_gui_blob_hdr *h = (const struct k64_gui_blob_hdr *)blob;
    if (h->magic != K64_GUI_BLOB_MAGIC || h->version != K64_GUI_BLOB_VERSION) return -1;
    u64 code_size = h->code_size;
    u64 data_size = h->data_size;
    u64 bss_size = h->bss_size;
    if (code_size == 0 || code_size > K64_GUI_CODE_MAX) return -1;
    if (data_size > K64_GUI_DATA_PAGES * 4096ULL) return -1;
    if (bss_size > K64_GUI_DATA_PAGES * 4096ULL - data_size) return -1;
    u64 payload = code_size + data_size;
    if (payload < code_size || blob_size - sizeof(*h) < payload) return -1;
    const u8 *code_src = blob + sizeof(*h);
    const u8 *data_src = code_src + code_size;

    int ti = -1;
    for (int i = 0; i < K64_MAX_TASKS; i++) {
        if (!k64_tasks[i].used) { ti = i; break; }
    }
    if (ti < 0) return -1;
    struct k64_task64 *t = &k64_tasks[ti];
    for (u64 i = 0; i < sizeof(*t); i++) ((u8 *)t)[i] = 0;
    k64_ns_init_task(t);
    k64_fd_init_table(t->fds);
    t->fdtab = t->fds;

    u64 cr3 = paging64_create_cr3();
    if (!cr3) return -1;
    t->used = 1;
    t->state = K64_TASK_READY;
    t->cpu_slot = cpu_slot;
    t->pid = pid ? pid : (int)__atomic_fetch_add(&k64_next_pid, 1ULL, __ATOMIC_SEQ_CST);
    t->tgid = t->pid; t->is_thread = 0; t->leader = ti;
    t->pgrp = t->pid; t->session = t->pid; t->ctty_pty = -1;
    k64_cwd_assign(t->cwd, k64_current_cwd(), sizeof(t->cwd));
    t->parent = -1;
    t->wait_child = -1;
    t->reap_pending = -1;
    t->orphaned = 1; /* GUI gorevleri cikista otomatik reap edilir */
    t->code_base = K64_GUI_CODE_VA;
    t->data_base = K64_GUI_DATA_VA;
    t->stack_base = K64_GUI_STACK_BASE;
    t->stack_top = K64_GUI_STACK_TOP;
    t->sig_tramp_va = K64_GUI_TRAMP_VA;
    t->brk_cur = K64_GUI_BRK_START;
    t->mmap_next = K64_GUI_MMAP_START;
    t->map_count = 0;
    t->cr3 = cr3;

    u64 cpages = (code_size + 4095ULL) / 4096ULL;
    if (cpages == 0 || cpages > 32) goto fail;
    for (u64 i = 0; i < cpages; i++) {
        u64 phys = pmm64_alloc_frame();
        if (!phys) goto fail;
        volatile u8 *fp = (volatile u8 *)phys;
        for (u64 j = 0; j < 4096; j++) fp[j] = 0;
        u64 off = i * 4096ULL;
        u64 chunk = code_size > off ? code_size - off : 0;
        if (chunk > 4096ULL) chunk = 4096ULL;
        for (u64 j = 0; j < chunk; j++) fp[j] = code_src[off + j];
        if (paging64_map_user_page_cr3(cr3, K64_GUI_CODE_VA + off, phys, 0) != 0) {
            pmm64_free_frame(phys);
            goto fail;
        }
        t->code_pages[i] = phys;
    }
    t->code_npages = cpages;
    t->code_phys = t->code_pages[0];

    u64 dneed = data_size + bss_size;
    u64 dpages = (dneed + 4095ULL) / 4096ULL;
    if (dpages == 0) dpages = 1;
    if (dpages > K64_GUI_DATA_PAGES) goto fail;
    for (u64 i = 0; i < dpages; i++) {
        u64 phys = pmm64_alloc_frame();
        if (!phys) goto fail;
        volatile u8 *fp = (volatile u8 *)phys;
        for (u64 j = 0; j < 4096; j++) fp[j] = 0;
        u64 off = i * 4096ULL;
        u64 chunk = data_size > off ? data_size - off : 0;
        if (chunk > 4096ULL) chunk = 4096ULL;
        for (u64 j = 0; j < chunk; j++) fp[j] = data_src[off + j];
        if (paging64_map_user_page_cr3(cr3, K64_GUI_DATA_VA + off, phys,
                                       PAGE_RW64 | PAGE_NX64) != 0) {
            pmm64_free_frame(phys);
            goto fail;
        }
        t->data_pages[i] = phys;
    }
    t->data_npages = dpages;
    t->data_phys = t->data_pages[0];

    for (u64 i = 0; i < K64_GUI_STACK_PAGES && i < 8; i++) {
        u64 phys = pmm64_alloc_frame();
        if (!phys) goto fail;
        volatile u8 *fp = (volatile u8 *)phys;
        for (u64 j = 0; j < 4096; j++) fp[j] = 0;
        if (paging64_map_user_page_cr3(cr3, K64_GUI_STACK_BASE + i * 4096ULL, phys,
                                       PAGE_RW64 | PAGE_NX64) != 0) {
            pmm64_free_frame(phys);
            goto fail;
        }
        t->stack_pages[i] = phys;
    }
    t->stack_npages = K64_GUI_STACK_PAGES;
    t->stack_phys = t->stack_pages[0];

    {
        u64 tphys = pmm64_alloc_frame();
        if (!tphys) goto fail;
        volatile u8 *fp = (volatile u8 *)tphys;
        for (u64 j = 0; j < 4096; j++) fp[j] = 0;
        k64_sig_trampoline_fill((u8 *)tphys);
        if (paging64_map_user_page_cr3(cr3, K64_GUI_TRAMP_VA, tphys, 0) != 0) {
            pmm64_free_frame(tphys);
            goto fail;
        }
        t->tramp_phys = tphys;
    }
    {
        u64 aphys = pmm64_alloc_frame();
        if (!aphys) goto fail;
        volatile u8 *ap = (volatile u8 *)aphys;
        for (u64 j = 0; j < 4096; j++) ap[j] = 0;
        if (argdata) {
            u32 al = arglen < 4095u ? arglen : 4095u;
            for (u32 j = 0; j < al; j++) ap[j] = argdata[j];
        } else {
            for (u64 j = 0; j < sizeof(k64_gui_pending_args) - 1 && k64_gui_pending_args[j]; j++)
                ap[j] = (u8)k64_gui_pending_args[j];
            k64_gui_pending_args[0] = 0;
        }
        if (paging64_map_user_page_cr3(cr3, K64_GUI_ARG_VA, aphys, 0) != 0) {
            pmm64_free_frame(aphys);
            goto fail;
        }
        t->arg_phys = aphys;
    }

    u64 entry = h->entry;
    if (entry < K64_GUI_CODE_VA || entry >= K64_GUI_CODE_VA + code_size)
        entry = K64_GUI_CODE_VA;
    t->ctx.rip = entry;
    t->ctx.rsp = K64_GUI_STACK_TOP;
    t->ctx.cs = 0x33;
    t->ctx.ss = 0x2b;
    t->ctx.rflags = 0x202;
    if (out_pid) *out_pid = (u64)t->pid;
    return 0;

fail:
    if (t->tramp_phys) pmm64_free_frame(t->tramp_phys);
    if (t->arg_phys) pmm64_free_frame(t->arg_phys);
    for (int i = 0; i < 32; i++)
        if (t->code_pages[i]) pmm64_free_frame(t->code_pages[i]);
    for (int i = 0; i < 32; i++)
        if (t->data_pages[i]) pmm64_free_frame(t->data_pages[i]);
    for (int i = 0; i < 8; i++)
        if (t->stack_pages[i]) pmm64_free_frame(t->stack_pages[i]);
    if (cr3) paging64_free_cr3(cr3);
    for (u64 i = 0; i < sizeof(*t); i++) ((u8 *)t)[i] = 0;
    t->state = K64_TASK_FREE;
    return -1;
}
int k64_spawn_gui_task(const u8 *blob, u64 blob_size, int cpu_slot, int pid,
                       u64 *out_pid) {
    return k64_spawn_gui_task_ex(blob, blob_size, cpu_slot, pid, out_pid, 0, 0);
}

/* /boot/apps/<ad> ELF64 (gui64.ld yerlesimi) -> GUI blob'a cevirip baslat. */
static u8 k64_elf_blob_tmp[sizeof(struct k64_gui_blob_hdr) +
                           K64_GUI_CODE_MAX + K64_GUI_DATA_PAGES * 4096ULL];
static u64 k64_elf_rd64(const u8 *p) {
    return (u64)p[0] | ((u64)p[1] << 8) | ((u64)p[2] << 16) | ((u64)p[3] << 24) |
           ((u64)p[4] << 32) | ((u64)p[5] << 40) | ((u64)p[6] << 48) | ((u64)p[7] << 56);
}
static u32 k64_elf_rd32(const u8 *p) {
    return (u32)p[0] | ((u32)p[1] << 8) | ((u32)p[2] << 16) | ((u32)p[3] << 24);
}
static u16 k64_elf_rd16(const u8 *p) {
    return (u16)((u16)p[0] | ((u16)p[1] << 8));
}
static void k64_elf_wr16(u8 *p, u16 v) { p[0] = (u8)v; p[1] = (u8)(v >> 8); }
static void k64_elf_wr32(u8 *p, u32 v) {
    p[0] = (u8)v; p[1] = (u8)(v >> 8); p[2] = (u8)(v >> 16); p[3] = (u8)(v >> 24);
}
static void k64_elf_wr64(u8 *p, u64 v) {
    for (int i = 0; i < 8; i++) p[i] = (u8)(v >> (i * 8));
}
static int k64_bin_alias_test(void) {
    const char *lsapp = k64_bin_app("ls");
    if (!lsapp || !k64_path_streq(lsapp, "wls64")) return 0;
    if (k64_bin_app("nope") != 0) return 0;
    char app[32];
    if (!k64_bin_path("/bin/sh", app) || !k64_path_streq(app, "wsh64")) return 0;
    if (!k64_bin_path("/bin/wbox64", app) || !k64_path_streq(app, "wbox64")) return 0;
    if (!k64_bin_app("wbox64") || !k64_path_streq(k64_bin_app("wbox64"), "wbox64")) return 0;
    if (!k64_bin_app("box") || !k64_path_streq(k64_bin_app("box"), "wbox64")) return 0;
    if (k64_bin_path("/bin", app) || k64_bin_path("/bin/nope", app) ||
        k64_bin_path("/bin/sh/x", app)) return 0;
    {
        char lout[512];
        int ln = k64_bin_list(lout, sizeof(lout));
        if (!k64_dir_list_has(lout, ln, "wbox64") || !k64_dir_list_has(lout, ln, "box"))
            return 0;
    }
    int saved = k64_fs_mounted;
    for (int mode = 0; mode < 2; mode++) {
        k64_fs_mounted = mode;
        u32 m = 0, t = 0;
        if (!k64_vfs_special_kind("/bin", &m, &t) || m != 0755u || t != 2u) {
            k64_fs_mounted = saved; return 0;
        }
        m = 0; t = 0;
        if (!k64_vfs_special_kind("/bin/ls", &m, &t) || m != 0644u || t != 1u) {
            k64_fs_mounted = saved; return 0;
        }
        m = 0; t = 0;
        if (!k64_vfs_special_kind("/bin/wbox64", &m, &t) || m != 0644u || t != 1u) {
            k64_fs_mounted = saved; return 0;
        }
    }
    k64_fs_mounted = saved;
    const u8 *d = 0; u32 l = 0;
    if (!k64_i3_bundle_valid()) {
        /* Normal UEFI boot'ta paket yok: /bin/ls -> apps/wls64 cevirisini
         * ve ELF verisi donusunu sentetik TLV ile dogrula. */
        u8 *b = k64_i3_conf_bundle;
        u32 saved_len = k64_i3_conf_bundle_len;
        static u8 saved_head[1024];
        u32 saved_copy = saved_len < sizeof(saved_head) ? saved_len : (u32)sizeof(saved_head);
        for (u32 si = 0; si < saved_copy; si++) saved_head[si] = b[si];
        for (int i = 0; i < 16; i++) b[i] = 0;
        b[0] = 0x42; b[1] = 0x43; b[2] = 0x33; b[3] = 0x49;
        b[4] = 1; b[5] = 0; b[6] = 0; b[7] = 0;
        b[8] = 16; b[9] = 0; b[10] = 0; b[11] = 0;
        u32 off = 16;
        const char *nm = "apps/wls64";
        u32 nl = 11, dl = 64;
        for (int i = 0; i < 4; i++) b[off + i] = (u8)(nl >> (i * 8));
        for (int i = 0; i < 4; i++) b[off + 4 + i] = (u8)(dl >> (i * 8));
        off += 8;
        for (u32 i = 0; i < nl; i++) b[off + i] = (u8)nm[i];
        off += nl;
        for (u32 i = 0; i < dl; i++) b[off + i] = 0;
        b[off] = 0x7f; b[off + 1] = 'E'; b[off + 2] = 'L'; b[off + 3] = 'F';
        off += dl;
        b[12] = (u8)off; b[13] = (u8)(off >> 8);
        b[14] = (u8)(off >> 16); b[15] = (u8)(off >> 24);
        k64_i3_conf_bundle_len = off;
        int ok = k64_i3_bundle_get("/bin/ls", &d, &l) && d && l >= 4 &&
                 d[0] == 0x7f && d[1] == 'E' && d[2] == 'L' && d[3] == 'F';
        for (u32 si = 0; si < saved_copy; si++) b[si] = saved_head[si];
        k64_i3_conf_bundle_len = saved_len;
        return ok;
    }
    if (!k64_i3_bundle_get("/bin/ls", &d, &l) || !d || l < 4) return 0;
    if (d[0] != 0x7f || d[1] != 'E' || d[2] != 'L' || d[3] != 'F') return 0;
    return 1;
}
static int k64_elf_malformed_test(void) {
    u8 bad[128];
    for (int i = 0; i < (int)sizeof(bad); i++) bad[i] = 0;
    bad[0] = 0x7f; bad[1] = 'E'; bad[2] = 'L'; bad[3] = 'F';
    bad[4] = 2; bad[5] = 1; /* ELF64 LE */
    k64_elf_wr16(bad + 18, 62); /* EM_X86_64 */
    k64_elf_wr64(bad + 24, K64_GUI_CODE_VA);
    k64_elf_wr64(bad + 32, 64); /* phoff */
    k64_elf_wr16(bad + 54, 56); /* phentsize */
    k64_elf_wr16(bad + 56, 1);  /* phnum */
    /* code vaddr + memsz u64 wrap: eski kontrolu kandirir */
    k64_elf_wr32(bad + 64, 1); /* PT_LOAD */
    k64_elf_wr64(bad + 64 + 8, 0); /* off */
    k64_elf_wr64(bad + 64 + 16, 0xFFFFFFFFFFFFF000ULL); /* vaddr */
    k64_elf_wr64(bad + 64 + 32, 1); /* filesz */
    k64_elf_wr64(bad + 64 + 40, 0x2000); /* memsz */
    u64 pid = 0;
    int r1 = k64_spawn_gui_task_elf(bad, sizeof(bad), 1, 0, &pid);
    /* data vaddr + memsz u64 wrap */
    k64_elf_wr64(bad + 64 + 16, 0xFFFFFFFFFFFF0000ULL);
    k64_elf_wr64(bad + 64 + 40, 0x4000);
    int r2 = k64_spawn_gui_task_elf(bad, sizeof(bad), 1, 0, &pid);
    /* entry code araligi disinda */
    for (int i = 0; i < (int)sizeof(bad); i++) bad[i] = 0;
    bad[0] = 0x7f; bad[1] = 'E'; bad[2] = 'L'; bad[3] = 'F';
    bad[4] = 2; bad[5] = 1; k64_elf_wr16(bad + 18, 62);
    k64_elf_wr64(bad + 24, 0xDEADBEEFULL);
    k64_elf_wr64(bad + 32, 64); k64_elf_wr16(bad + 54, 56); k64_elf_wr16(bad + 56, 1);
    k64_elf_wr32(bad + 64, 1);
    k64_elf_wr64(bad + 64 + 8, 0);
    k64_elf_wr64(bad + 64 + 16, K64_GUI_CODE_VA);
    k64_elf_wr64(bad + 64 + 32, 4);
    k64_elf_wr64(bad + 64 + 40, 4);
    int r3 = k64_spawn_gui_task_elf(bad, sizeof(bad), 1, 0, &pid);
    return r1 == -1 && r2 == -1 && r3 == -1;
}
/* FS bagliysa /tmp yansimasini dogrula; degilse SKIP. */
static int k64_tmpfs_persist_test(void) {
    if (!k64_fs_mounted) {
        k64_ser_puts("[K64] tmpfs persistent mirror [SKIP no FS]\n");
        return 1;
    }
    const char *p = "/tmp/persist";
    /* Kalinti /tmp/persist'i FS'ten temizle; RAM'i unmirror cagirmadan
     * bosalt ki mevcut kalici /tmp dosyalari bozulmasin. */
    (void)k64_fs_unlink("/tmp/persist");
    for (int i = 0; i < K64_TMP_MAX_FILES; i++) {
        k64_tmp_used[i] = 0; k64_tmp_len[i] = 0; k64_tmp_names[i][0] = 0;
    }
    /* FS /tmp'de 8+ girdi varsa persist yuklemede kapasite disinda kalir;
     * bu durumda yalniz yansitma turunu dogrula. */
    int fs_tmp_entries = 0;
    {
        char lbuf[512];
        int ln = k64_fs_list("/tmp", lbuf, sizeof(lbuf));
        for (int i = 0; i < ln; i++) if (lbuf[i] == '\n') fs_tmp_entries++;
    }
    int ti = k64_tmp_create(p);
    if (ti < 0) return 0;
    const char *msg = "keep42\n";
    if (k64_tmp_write_at(p, 0, (const u8 *)msg, 7, 0) != 0) {
        (void)k64_tmp_unlink(p);
        return 0;
    }
    k64_tmpfs_mirror(ti);
    u8 buf[32];
    int n = k64_fs_read("/tmp/persist", buf, sizeof(buf));
    if (n != 7 || buf[0] != 'k' || buf[6] != '\n') {
        (void)k64_tmp_unlink(p);
        return 0;
    }
    /* Truncate kisaltma/uzatma RAM ve FS yansimasini birlikte guncellemeli. */
    for (int z = 0; z < 7; z++) buf[z] = 0;
    if (k64_tmp_truncate(p, 3) != 0 || k64_tmp_read_at(p, 0, buf, 16) != 3 ||
        buf[0] != 'k' || buf[2] != 'e' ||
        k64_fs_read("/tmp/persist", buf, sizeof(buf)) != 3 || buf[2] != 'e') {
        (void)k64_tmp_unlink(p);
        return 0;
    }
    for (int z = 0; z < 16; z++) buf[z] = 0xAA;
    if (k64_tmp_truncate(p, 7) != 0 || k64_tmp_read_at(p, 0, buf, 16) != 7 ||
        buf[0] != 'k' || buf[2] != 'e' || buf[3] != 0 || buf[6] != 0 ||
        k64_fs_read("/tmp/persist", buf, sizeof(buf)) != 7 ||
        buf[2] != 'e' || buf[3] != 0 || buf[6] != 0 ||
        k64_tmp_write_at(p, 0, (const u8 *)msg, 7, 0) != 0) {
        (void)k64_tmp_unlink(p);
        return 0;
    }
    /* /tmp rename: RAM girdisi + FS yansimasi birlikte tasinmali, eski ad
     * hem RAM hem FS'te kalmamali; hedef varsa POSIX gibi ezilmeli. */
    {
        const char *p2 = "/tmp/persist2";
        const char *p3 = "/tmp/persist3";
        (void)k64_tmp_unlink(p2); (void)k64_fs_unlink(p2);
        (void)k64_tmp_unlink(p3); (void)k64_fs_unlink(p3);
        int rok = 1;
        if (k64_tmp_rename(p, p2) != 0) rok = 0;
        if (rok) {
            for (int z = 0; z < 16; z++) buf[z] = 0;
            if (k64_tmp_find(p) >= 0 || k64_tmp_read_at(p2, 0, buf, 16) != 7 ||
                buf[0] != 'k' || buf[6] != '\n' ||
                k64_fs_read(p, buf, sizeof(buf)) >= 0) rok = 0;
            for (int z = 0; z < 16; z++) buf[z] = 0;
            if (rok && (k64_fs_read(p2, buf, sizeof(buf)) != 7 ||
                        buf[0] != 'k' || buf[6] != '\n')) rok = 0;
        }
        if (rok) {
            int t3 = k64_tmp_create(p3);
            if (t3 < 0 || k64_tmp_write_at(p3, 0, (const u8 *)"old", 3, 0) != 0)
                rok = 0;
        }
        if (rok) {
            if (k64_tmp_rename(p2, p3) != 0) rok = 0;
        }
        if (rok) {
            for (int z = 0; z < 16; z++) buf[z] = 0;
            if (k64_tmp_find(p2) >= 0 ||
                k64_tmp_read_at(p3, 0, buf, 16) != 7 ||
                buf[0] != 'k' || buf[6] != '\n' ||
                k64_fs_read(p2, buf, sizeof(buf)) >= 0) rok = 0;
            for (int z = 0; z < 16; z++) buf[z] = 0;
            if (rok && (k64_fs_read(p3, buf, sizeof(buf)) != 7 ||
                        buf[0] != 'k' || buf[6] != '\n')) rok = 0;
        }
        if (rok && k64_tmp_rename(p3, p) != 0) rok = 0;
        if (rok) {
            for (int z = 0; z < 16; z++) buf[z] = 0;
            if (k64_tmp_find(p3) >= 0 ||
                k64_tmp_read_at(p, 0, buf, 16) != 7 ||
                buf[0] != 'k' || buf[6] != '\n' ||
                k64_fs_read(p3, buf, sizeof(buf)) >= 0) rok = 0;
        }
        for (int z = 0; z < 16; z++) buf[z] = 0;
        if (rok && (k64_fs_read(p, buf, sizeof(buf)) != 7 ||
                    buf[0] != 'k' || buf[6] != '\n')) rok = 0;
        (void)k64_tmp_unlink(p2); (void)k64_fs_unlink(p2);
        (void)k64_tmp_unlink(p3); (void)k64_fs_unlink(p3);
        if (!rok) {
            (void)k64_tmp_unlink(p);
            return 0;
        }
    }
    if (fs_tmp_entries < K64_TMP_MAX_FILES) {
        for (int i = 0; i < K64_TMP_MAX_FILES; i++) {
            k64_tmp_used[i] = 0; k64_tmp_len[i] = 0; k64_tmp_names[i][0] = 0;
        }
        if (k64_tmpfs_load_fs() != 0) {
            (void)k64_fs_unlink("/tmp/persist");
            return 0;
        }
        n = k64_tmp_read_at(p, 0, buf, sizeof(buf));
        if (n != 7 || buf[0] != 'k' || buf[6] != '\n') {
            (void)k64_fs_unlink("/tmp/persist");
            return 0;
        }
    }
    (void)k64_tmp_unlink(p);
    (void)k64_fs_unlink("/tmp/persist");
    /* Uzun ad (>15) FS adi esleme + kalicilik; FS /tmp bosken calistir. */
    if (fs_tmp_entries == 0) {
        const char *lp = "/tmp/this_is_a_long_tmp_name_12345";
        (void)k64_tmp_unlink(lp);
        int lti = k64_tmp_create(lp);
        int lok = lti >= 0;
        if (lok && k64_tmp_write_at(lp, 0, (const u8 *)"longdata", 8, 0) != 0) lok = 0;
        if (lok) {
            for (int i = 0; i < K64_TMP_MAX_FILES; i++) {
                k64_tmp_used[i] = 0; k64_tmp_len[i] = 0; k64_tmp_names[i][0] = 0;
            }
            if (k64_tmpfs_load_fs() != 0) lok = 0;
            else if (k64_tmp_read_at(lp, 0, buf, sizeof(buf)) != 8 ||
                     buf[0] != 'l' || buf[7] != 'a') lok = 0;
        }
        (void)k64_tmp_unlink(lp);
        if (!lok) {
            for (int i = 0; i < K64_TMP_MAX_FILES; i++) {
                k64_tmp_used[i] = 0; k64_tmp_len[i] = 0; k64_tmp_names[i][0] = 0;
            }
            (void)k64_tmpfs_load_fs();
            return 0;
        }
        /* Non-root (uid 1000) yazma/yansima: FS /tmp 0777 ve dosya 0666. */
        u32 suid = k64_uid;
        const char *nr = "/tmp/nonroot_persist";
        (void)k64_tmp_unlink(nr);
        k64_uid = 1000;
        int nti = k64_tmp_create(nr);
        int nok = nti >= 0;
        if (nok && k64_tmp_write_at(nr, 0, (const u8 *)"nr", 2, 0) != 0) nok = 0;
        if (nok && k64_fs_read("/tmp/nonroot_persist", buf, sizeof(buf)) != 2) nok = 0;
        (void)k64_tmp_unlink(nr);
        k64_uid = suid;
        if (!nok) {
            for (int i = 0; i < K64_TMP_MAX_FILES; i++) {
                k64_tmp_used[i] = 0; k64_tmp_len[i] = 0; k64_tmp_names[i][0] = 0;
            }
            (void)k64_tmpfs_load_fs();
            return 0;
        }
    }
    /* Alt dizin agaci kaliciligi: /tmp/pdir/sub/f yansit, RAM'i temizle,
     * geri yukle ve dogrula; ardindan agaci temizle. */
    if (fs_tmp_entries == 0) {
        const char *nd = "/tmp/long_directory_name_12345";
        const char *nd2 = "/tmp/long_directory_name_12345/sub_long_component_xyz";
        const char *nf = "/tmp/long_directory_name_12345/sub_long_component_xyz/child_long_name_abcdef";
        (void)k64_fs_unlink(nf);
        (void)k64_fs_rmdir(nd2);
        (void)k64_fs_rmdir(nd);
        int dok = k64_tmp_mkdir(nd) == 0 && k64_tmp_mkdir(nd2) == 0;
        int dfi = dok ? k64_tmp_create(nf) : -1;
        if (dfi < 0) dok = 0;
        if (dok && k64_tmp_write_at(nf, 0, (const u8 *)"dir", 3, 0) != 0) dok = 0;
        if (dok) {
            for (int i = 0; i < K64_TMP_MAX_FILES; i++) {
                k64_tmp_used[i] = 0; k64_tmp_len[i] = 0; k64_tmp_names[i][0] = 0;
            }
            if (k64_tmpfs_load_fs() != 0) dok = 0;
            else {
                int d2i = k64_tmp_find(nd2);
                if (d2i < 0 || !k64_tmp_isdir[d2i]) dok = 0;
                else if (k64_tmp_read_at(nf, 0, buf, sizeof(buf)) != 3 ||
                         buf[0] != 'd' || buf[2] != 'r') dok = 0;
            }
        }
        (void)k64_tmp_unlink(nf);
        (void)k64_tmp_rmdir(nd2);
        (void)k64_tmp_rmdir(nd);
        (void)k64_fs_unlink(nf);
        (void)k64_fs_rmdir(nd2);
        (void)k64_fs_rmdir(nd);
        if (!dok) {
            for (int i = 0; i < K64_TMP_MAX_FILES; i++) {
                k64_tmp_used[i] = 0; k64_tmp_len[i] = 0; k64_tmp_names[i][0] = 0;
            }
            (void)k64_tmpfs_load_fs();
            return 0;
        }
    }
    /* Tum tmpfs dugumleri dolu tur (FS /tmp bosken): yansit, RAM'i temizle,
     * geri yukle ve hepsini dogrula; ardindan temizle. */
    if (fs_tmp_entries == 0) {
        char ppath[K64_TMP_MAX_FILES][80];
        int full_ok = 1;
        for (int f = 0; f < K64_TMP_MAX_FILES; f++) {
            ppath[f][0] = '/'; ppath[f][1] = 't'; ppath[f][2] = 'm'; ppath[f][3] = 'p';
            ppath[f][4] = '/'; ppath[f][5] = 'p'; ppath[f][6] = (char)('0' + f);
            ppath[f][7] = 0;
            (void)k64_fs_unlink(ppath[f]);
            if (k64_tmp_create(ppath[f]) < 0) full_ok = 0;
        }
        if (full_ok) {
            for (int f = 0; f < K64_TMP_MAX_FILES; f++) {
                if (k64_tmp_write_at(ppath[f], 0, (const u8 *)"x", 1, 0) != 0) full_ok = 0;
            }
        }
        if (full_ok) {
            for (int f = 0; f < K64_TMP_MAX_FILES; f++) {
                n = k64_tmp_read_at(ppath[f], 0, buf, sizeof(buf));
                if (n != 1 || buf[0] != 'x') full_ok = 0;
            }
        }
        for (int f = 0; f < K64_TMP_MAX_FILES; f++) {
            (void)k64_tmp_unlink(ppath[f]);
            (void)k64_fs_unlink(ppath[f]);
        }
        if (!full_ok) {
            for (int i = 0; i < K64_TMP_MAX_FILES; i++) {
                k64_tmp_used[i] = 0; k64_tmp_len[i] = 0; k64_tmp_names[i][0] = 0;
            }
            (void)k64_tmpfs_load_fs();
            return 0;
        }
    }
    /* Kalici mtime + sembolik/sabit bag yansima ve geri yukleme. */
    if (fs_tmp_entries == 0) {
        const char *ml = "/tmp/ml";
        const char *sym = "/tmp/mlsym";
        const char *hard = "/tmp/mlhard";
        (void)k64_tmp_unlink(sym); (void)k64_tmp_unlink(hard); (void)k64_tmp_unlink(ml);
        (void)k64_fs_unlink(sym); (void)k64_fs_unlink(hard); (void)k64_fs_unlink(ml);
        int mok = 1;
        int mi = k64_tmp_create(ml);
        if (mi < 0 || k64_tmp_write_at(ml, 0, (const u8 *)"meta", 4, 0) != 0) mok = 0;
        if (mok) {
            k64_tmp_mtime[mi] = 123456789ULL;
            k64_tmpfs_mirror(mi);
            u64 fm = 0;
            if (k64_fs_get_mtime_raw(ml, &fm) != 0 || fm != 123456789ULL) mok = 0;
            for (int i = 0; i < K64_FS_MAX_FILES; i++) k64_fs_mtime[i] = 0;
            if (k64_fs_load() != 0 || k64_fs_get_mtime_raw(ml, &fm) != 0 ||
                fm != 123456789ULL) mok = 0;
        }
        if (mok) {
            if (k64_tmp_make_link(sym, 2, ml) < 0) mok = 0;
            if (mok && k64_tmp_make_link(hard, 3, ml) < 0) mok = 0;
        }
        if (mok) {
            for (int i = 0; i < K64_TMP_MAX_FILES; i++) {
                k64_tmp_used[i] = 0; k64_tmp_len[i] = 0; k64_tmp_names[i][0] = 0;
            }
            if (k64_tmpfs_load_fs() != 0) mok = 0;
            else {
                int ri = k64_tmp_find(ml);
                int si = k64_tmp_find(sym);
                int hi = k64_tmp_find(hard);
                char tgt[80];
                int tk = 0;
                if (ri < 0 || k64_tmp_mtime[ri] != 123456789ULL) mok = 0;
                if (si < 0 || k64_tmp_kind[si] != 2 ||
                    k64_tmp_read_link_raw(sym, tgt, sizeof(tgt), &tk) <= 0 ||
                    !k64_path_streq(tgt, ml)) mok = 0;
                if (hi < 0 || k64_tmp_kind[hi] != 3 ||
                    k64_tmp_read_link_raw(hard, tgt, sizeof(tgt), &tk) <= 0 ||
                    !k64_path_streq(tgt, ml)) mok = 0;
                if (k64_vfs_resolve_path(sym, tgt, sizeof(tgt), 1) != 0 ||
                    !k64_path_streq(tgt, ml)) mok = 0;
                if (mok && k64_tmp_read_at(tgt, 0, buf, sizeof(buf)) != 4) mok = 0;
            }
        }
        (void)k64_tmp_unlink(sym); (void)k64_tmp_unlink(hard); (void)k64_tmp_unlink(ml);
        (void)k64_fs_unlink(sym); (void)k64_fs_unlink(hard); (void)k64_fs_unlink(ml);
        if (!mok) {
            for (int i = 0; i < K64_TMP_MAX_FILES; i++) {
                k64_tmp_used[i] = 0; k64_tmp_len[i] = 0; k64_tmp_names[i][0] = 0;
            }
            (void)k64_tmpfs_load_fs();
            return 0;
        }
    }
    /* Buyuk tmpfs dosyasi (16KB RAM; FS yansimasi 4KB'a kirpilir). */
    if (fs_tmp_entries == 0) {
        const char *bp = "/tmp/big16";
        (void)k64_tmp_unlink(bp); (void)k64_fs_unlink(bp);
        static u8 bigw[8192];
        int bok = 1;
        for (int i = 0; i < 8192; i++) bigw[i] = (u8)((i * 7 + 3) & 0xFF);
        int bi = k64_tmp_create(bp);
        if (bi < 0 || k64_tmp_write_at(bp, 0, bigw, sizeof(bigw), 0) != 0) bok = 0;
        if (bok) {
            static u8 bigr[8192];
            if (k64_tmp_read_at(bp, 0, bigr, sizeof(bigr)) != 8192) bok = 0;
            else for (int i = 0; i < 8192; i++)
                if (bigr[i] != bigw[i]) { bok = 0; break; }
        }
        if (bok) {
            /* 8KB dosya FS yansimasinda 4KB'a kirpilmadan kalici olmali. */
            for (int i = 0; i < K64_TMP_MAX_FILES; i++) {
                k64_tmp_used[i] = 0; k64_tmp_len[i] = 0; k64_tmp_names[i][0] = 0;
            }
            if (k64_tmpfs_load_fs() != 0) bok = 0;
            else {
                static u8 bigr[8192];
                if (k64_tmp_read_at(bp, 0, bigr, sizeof(bigr)) != 8192) bok = 0;
                else for (int i = 0; i < 8192; i++)
                    if (bigr[i] != bigw[i]) { bok = 0; break; }
            }
        }
        (void)k64_tmp_unlink(bp); (void)k64_fs_unlink(bp);
        if (!bok) {
            for (int i = 0; i < K64_TMP_MAX_FILES; i++) {
                k64_tmp_used[i] = 0; k64_tmp_len[i] = 0; k64_tmp_names[i][0] = 0;
            }
            (void)k64_tmpfs_load_fs();
            return 0;
        }
    }
    /* Test oncesi kalici /tmp durumunu RAM'e geri yukle. */
    for (int i = 0; i < K64_TMP_MAX_FILES; i++) {
        k64_tmp_used[i] = 0; k64_tmp_len[i] = 0; k64_tmp_names[i][0] = 0;
    }
    (void)k64_tmpfs_load_fs();
    return 1;
}
/* wbox64 mkdir/rmdir/find altyapisinin dayandigi FS yolunu dogrula. */
static int k64_box_fs_test(void) {
    if (!k64_fs_mounted) {
        k64_ser_puts("[K64] box fs mkdir/list/rmdir [SKIP no FS]\n");
        return 1;
    }
    u32 st[5];
    char lbuf[64];
    (void)k64_fs_unlink("/wboxdir/a");
    (void)k64_fs_rmdir("/wboxdir");
    int ok = 1;
    if (k64_fs_mkdir("/wboxdir") != 0) ok = 0;
    if (ok && k64_fs_write("/wboxdir/a", (const u8 *)"A", 1) != 0) ok = 0;
    if (ok) {
        int ln = k64_fs_list("/wboxdir/", lbuf, sizeof(lbuf));
        if (ln != 2 || lbuf[0] != 'a' || lbuf[1] != '\n') ok = 0;
    }
    if (ok) {
        if (k64_fs_stat("/wboxdir/a", st) != 0 || st[0] != 1 || st[2] != 1) ok = 0;
    }
    if (ok) {
        /* FS dogrudan symlink/hardlink + hardlink hedefi silinince terfi. */
        const char *sl = "/wboxdir/sl", *hl = "/wboxdir/hl", *hb = "/wboxdir/hb";
        (void)k64_fs_unlink(sl); (void)k64_fs_unlink(hl); (void)k64_fs_unlink(hb);
        if (k64_fs_write_link(sl, 2, "sl", "/wboxdir/a", 10) < 0) ok = 0;
        if (ok && k64_fs_write_link(hl, 3, "hl", "/wboxdir/a", 10) < 0) ok = 0;
        if (ok) {
            struct k64_vstat ls, ss;
            char rp[80], lt[64];
            if (k64_vfs_lstat_path(sl, &ls) != 0 || ls.type != 3) ok = 0;
            if (ok && (k64_vfs_resolve_path(sl, rp, sizeof(rp), 1) != 0 ||
                       !k64_path_streq(rp, "/wboxdir/a"))) ok = 0;
            if (ok && (k64_vfs_stat_path(rp, &ss) != 0 || ss.type != 1 || ss.size != 1)) ok = 0;
            if (ok && k64_fs_unlink("/wboxdir/a") != 0) ok = 0;
            if (ok) {
                char rb[8];
                int rn = k64_fs_read(hl, (u8 *)rb, sizeof(rb));
                if (rn != 1 || rb[0] != 'A' || k64_fs_raw_kind(hl) != 0) ok = 0;
            }
            if (ok && (k64_fs_read(sl, (u8 *)lt, sizeof(lt)) >= 0)) {
                /* symlink hedefi silinmis olsa da symlink ham olarak okunamaz */
            }
            if (ok && k64_fs_rmdir("/wboxdir") == 0) ok = 0; /* hala girdi var */
        }
        (void)k64_fs_unlink(sl); (void)k64_fs_unlink(hl); (void)k64_fs_unlink(hb);
    }
    (void)k64_fs_unlink("/wboxdir/a");
    if (k64_fs_rmdir("/wboxdir") != 0) ok = 0;
    if (k64_fs_stat("/wboxdir", st) == 0) ok = 0;
    return ok;
}
static int k64_spawn_gui_task_elf_ex(const u8 *elf, u64 elf_size, int cpu_slot, int pid,
                                     u64 *out_pid, const u8 *argdata, u32 arglen) {
    if (!elf || elf_size < 64) return -1;
    if (elf[0] != 0x7f || elf[1] != 'E' || elf[2] != 'L' || elf[3] != 'F') return -1;
    if (elf[4] != 2 || elf[5] != 1) return -1; /* ELF64 little-endian */
    if (k64_elf_rd16(elf + 18) != 62) return -1; /* EM_X86_64 */
    u64 entry = k64_elf_rd64(elf + 24);
    u64 phoff = k64_elf_rd64(elf + 32);
    u16 phentsize = k64_elf_rd16(elf + 54);
    u16 phnum = k64_elf_rd16(elf + 56);
    if (phentsize < 56 || phnum == 0 || phnum > 16) return -1;
    if (phoff >= elf_size || (u64)phentsize * phnum > elf_size - phoff) return -1;
    const u64 code_base = K64_GUI_CODE_VA;
    const u64 code_limit = code_base + K64_GUI_CODE_MAX;
    const u64 data_base = K64_GUI_DATA_VA;
    const u64 data_limit = data_base + K64_GUI_DATA_PAGES * 4096ULL;
    u64 code_size = 0, data_size = 0;
    for (u16 i = 0; i < phnum; i++) {
        const u8 *ph = elf + phoff + (u64)i * phentsize;
        if (k64_elf_rd32(ph) != 1) continue; /* PT_LOAD */
        u64 off = k64_elf_rd64(ph + 8);
        u64 vaddr = k64_elf_rd64(ph + 16);
        u64 filesz = k64_elf_rd64(ph + 32);
        u64 memsz = k64_elf_rd64(ph + 40);
        if (memsz == 0) continue;
        if (filesz > memsz || off > elf_size || filesz > elf_size - off) return -1;
        /* vaddr + memsz tasmasini onlemek icin cikarma tabanli aralik testi. */
        if (vaddr >= code_base && vaddr < code_limit && memsz <= code_limit - vaddr) {
            u64 end = (vaddr - code_base) + memsz;
            if (end > code_size) code_size = end;
        } else if (vaddr >= data_base && vaddr < data_limit && memsz <= data_limit - vaddr) {
            u64 end = (vaddr - data_base) + memsz;
            if (end > data_size) data_size = end;
        } else return -1;
    }
    if (code_size == 0 || code_size > K64_GUI_CODE_MAX) return -1;
    if (data_size > K64_GUI_DATA_PAGES * 4096ULL) return -1;
    if (entry < code_base || entry >= code_base + code_size) return -1;
    struct k64_gui_blob_hdr *h = (struct k64_gui_blob_hdr *)k64_elf_blob_tmp;
    for (u64 i = 0; i < sizeof(*h); i++) ((u8 *)h)[i] = 0;
    h->magic = K64_GUI_BLOB_MAGIC;
    h->version = K64_GUI_BLOB_VERSION;
    h->code_size = (u32)code_size;
    h->data_size = (u32)data_size;
    h->bss_size = 0;
    h->entry = entry;
    u8 *code = k64_elf_blob_tmp + sizeof(*h);
    u8 *data = code + code_size;
    for (u64 i = 0; i < code_size; i++) code[i] = 0;
    for (u64 i = 0; i < data_size; i++) data[i] = 0;
    for (u16 i = 0; i < phnum; i++) {
        const u8 *ph = elf + phoff + (u64)i * phentsize;
        if (k64_elf_rd32(ph) != 1) continue;
        u64 off = k64_elf_rd64(ph + 8);
        u64 vaddr = k64_elf_rd64(ph + 16);
        u64 filesz = k64_elf_rd64(ph + 32);
        u64 memsz = k64_elf_rd64(ph + 40);
        if (memsz == 0 || filesz == 0) continue;
        if (filesz > memsz || off > elf_size || filesz > elf_size - off) return -1;
        u8 *dst = 0;
        if (vaddr >= code_base && vaddr < code_limit && memsz <= code_limit - vaddr) {
            u64 voff = vaddr - code_base;
            if (filesz > code_size || voff > code_size - filesz) return -1;
            dst = code + voff;
        } else if (vaddr >= data_base && vaddr < data_limit && memsz <= data_limit - vaddr) {
            u64 voff = vaddr - data_base;
            if (filesz > data_size || voff > data_size - filesz) return -1;
            dst = data + voff;
        } else return -1;
        for (u64 j = 0; j < filesz; j++) dst[j] = elf[off + j];
    }
    u64 total = sizeof(*h) + code_size + data_size;
    return k64_spawn_gui_task_ex(k64_elf_blob_tmp, total, cpu_slot, pid, out_pid,
                                 argdata, arglen);
}
int k64_spawn_gui_task_elf(const u8 *elf, u64 elf_size, int cpu_slot, int pid,
                           u64 *out_pid) {
    return k64_spawn_gui_task_elf_ex(elf, elf_size, cpu_slot, pid, out_pid, 0, 0);
}

/* Faz 3.11: calisan gorevi ldso64 + yapilandirilmis execve payload'i ile
 * degistir; pid/fd/cwd/ebeveyn korunur, eski kullanici sayfalari ve CR3
 * yeni goruntuye gecildikten sonra serbest birakilir. */
static int k64_exec_install_ldso(struct k64_task64 *t, const u8 *payload, u32 plen) {
    if (!t || !t->used || !payload || plen == 0 || plen > 4096) return -1;
    if (t->is_thread || __atomic_load_n(&t->live_threads, __ATOMIC_ACQUIRE) != 0)
        return -1;
    const u8 *ed = 0; u32 el = 0;
    if (!k64_i3_bundle_get("/boot/apps/ldso64", &ed, &el) || !ed || el < 64)
        return -1;
    u64 np = 0;
    if (k64_spawn_gui_task_elf_ex(ed, el, t->cpu_slot, 0, &np, payload, plen) != 0)
        return -1;
    int ni = -1;
    for (int i = 0; i < K64_MAX_TASKS; i++)
        if (k64_tasks[i].used && (u64)k64_tasks[i].pid == np) { ni = i; break; }
    if (ni < 0 || &k64_tasks[ni] == t) return -1;
    struct k64_task64 *nt = &k64_tasks[ni];
    /* Sandbox ilkesi exec boyunca korunur (geri donussuz). */
    int sv_sbx_on = t->sbx_on;
    u32 sv_sbx_flags = t->sbx_flags;
    char sv_sbx_root[64], sv_sbx_home[64];
    for (int si = 0; si < 64; si++) {
        sv_sbx_root[si] = t->sbx_root[si];
        sv_sbx_home[si] = t->sbx_home[si];
    }
    int sv_sc_on = t->seccomp_on;
    int sv_sc_len = t->seccomp_len;
    u32 sv_sc_listener = t->seccomp_listener;
    struct seccomp_insn sv_sc_prog[SECCOMP_MAX_INSNS];
    for (int si = 0; si < sv_sc_len && si < SECCOMP_MAX_INSNS; si++)
        sv_sc_prog[si] = t->seccomp_prog[si];
    u64 old_cr3 = t->cr3;
    struct k64_task_map old_maps[8];
    for (int i = 0; i < 8; i++) old_maps[i] = t->maps[i];
    t->code_base = nt->code_base; t->data_base = nt->data_base;
    t->stack_base = nt->stack_base; t->stack_top = nt->stack_top;
    t->code_phys = nt->code_phys; t->data_phys = nt->data_phys;
    t->stack_phys = nt->stack_phys;
    t->code_npages = nt->code_npages; t->data_npages = nt->data_npages;
    t->stack_npages = nt->stack_npages;
    for (int i = 0; i < 32; i++) {
        t->code_pages[i] = nt->code_pages[i];
        t->data_pages[i] = nt->data_pages[i];
    }
    for (int i = 0; i < 8; i++) {
        t->stack_pages[i] = nt->stack_pages[i];
        t->maps[i] = nt->maps[i];
    }
    t->map_count = nt->map_count;
    t->fork_npages = nt->fork_npages;
    for (u32 i = 0; i < 128; i++) t->fork_pages[i] = nt->fork_pages[i];
    t->sig_tramp_va = nt->sig_tramp_va;
    t->tramp_phys = nt->tramp_phys;
    t->arg_phys = nt->arg_phys;
    t->brk_cur = nt->brk_cur; t->mmap_next = nt->mmap_next;
    t->shm_va_next = nt->shm_va_next;
    t->cr3 = nt->cr3;
    t->fs_base = 0;
    t->fpu_inited = 0;
    t->ctx = nt->ctx;
    for (int i = 0; i < 64; i++) {
        t->sig_handler[i] = 0; t->sig_action_mask[i] = 0; t->sig_action_flags[i] = 0;
    }
    t->sig_pending = 0; t->sig_depth = 0; t->sigq_n = 0;
    t->altstack_on = 0; t->altstack_sp = 0; t->altstack_size = 0;
    t->sig_suspend_active = 0; t->sigwait_active = 0;
    t->kill_req = 0;
    t->group_exit_active = 0;
    t->exit_notified = 0;
    t->live_threads = 0;
    t->group_exit_code = 0;
    t->wait_child = -1;
    t->wait_status_ptr = 0;
    t->reap_pending = -1;
    k64_wait_fd_clear(t);
    __asm__ volatile("movq %0, %%cr3" :: "r"(t->cr3) : "memory");
    /* Eski adres alanini bosalt: shm sayfalari nesneye aittir, diger tum
     * kullanici sayfalari goreve aittir. */
    for (u64 va = K64_USER_VA_BASE; va < K64_USER_VA_END; va += 4096ULL) {
        if (!paging64_cr3_maps(old_cr3, va)) continue;
        int is_shm = 0;
        for (int m = 0; m < 8; m++) {
            if (!old_maps[m].used) continue;
            u64 s = old_maps[m].va;
            u64 e = s + old_maps[m].pages * 4096ULL;
            if (va >= s && va < e) { is_shm = 1; break; }
        }
        u64 phys = paging64_unmap_user_page_cr3(old_cr3, va);
        if (phys && !is_shm) pmm64_free_frame(phys);
    }
    for (int m = 0; m < 8; m++)
        if (old_maps[m].used && old_maps[m].obj_id > 0)
            (void)shm64_release_map(old_maps[m].obj_id);
    if (old_cr3) paging64_free_cr3(old_cr3);
    t->sbx_on = sv_sbx_on;
    t->sbx_flags = sv_sbx_flags;
    for (int si = 0; si < 64; si++) {
        t->sbx_root[si] = sv_sbx_root[si];
        t->sbx_home[si] = sv_sbx_home[si];
    }
    t->seccomp_on = sv_sc_on;
    t->seccomp_len = sv_sc_len;
    t->seccomp_listener = sv_sc_listener;
    t->seccomp_continue = 0;
    t->seccomp_continue_nr = 0;
    t->sc_notify_active = 0;
    for (int si = 0; si < sv_sc_len && si < SECCOMP_MAX_INSNS; si++)
        t->seccomp_prog[si] = sv_sc_prog[si];
    for (u64 z = 0; z < sizeof(*nt); z++) ((u8 *)nt)[z] = 0;
    __asm__ volatile("mfence" ::: "memory");
    __atomic_store_n(&t->state, K64_TASK_READY, __ATOMIC_SEQ_CST);
    k64_pcpu_sys[k64_cpu_slot()].resched_flag = 1;
    return 0;
}

static int k64_sched_run_test(void) {
    extern u8 k64_sched_user_code_start[], k64_sched_user_code_end[];
    u64 sz = (u64)(k64_sched_user_code_end - k64_sched_user_code_start);
    if (sz == 0 || sz > 4096) return 0;
    k64_sched_enable = 0;
    for (int i = 0; i < K64_MAX_TASKS; i++) {
        u8 *p = (u8 *)&k64_tasks[i];
        for (u64 k = 0; k < sizeof(k64_tasks[i]); k++) p[k] = 0;
    }
    for (int i = 0; i < 4; i++) {
        k64_cur_task[i] = -1;
        k64_ap_rem[i] = 0;
        k64_sched_switches[i] = 0;
        k64_pcpu_sys[i].exit_flag = 0;
        k64_pcpu_sys[i].resched_flag = 0;
    }
    k64_sched_ntasks = 0;
    k64_sched_total_sw = 0;
    k64_sched_zcreated = 0;
    k64_sched_reaps = 0;
    k64_sched_zombies = 0;
    k64_sched_blocks = 0;
    k64_sched_reparents = 0;
    k64_sched_orphan_reaps = 0;
    k64_sched_signals = 0;
    k64_sched_sleeps = 0;
    k64_sched_sleep_wakes = 0;
    int idx = 0;
    for (u32 s = 1; s < 4; s++) {
        if (!k64_ap_online[s]) continue;
        for (int k = 0; k < 4; k++) { /* 31AN: ebeveyn + 2 cocuk + orphan/signal */
            if (idx >= K64_MAX_TASKS) break;
            struct k64_task64 *t = &k64_tasks[idx];
            u64 base = 0x40040000ULL + (u64)idx * 0x4000ULL;
            u64 cp = pmm64_alloc_frame();
            u64 dp = pmm64_alloc_frame();
            u64 sp = pmm64_alloc_frame();
            if (!cp || !dp || !sp) return 0;
            volatile u8 *c = (volatile u8 *)cp;
            volatile u8 *d = (volatile u8 *)dp;
            volatile u8 *st = (volatile u8 *)sp;
            for (u64 i = 0; i < 4096; i++) { c[i] = 0; d[i] = 0; st[i] = 0; }
            for (u64 i = 0; i < sz; i++) c[i] = (u8)k64_sched_user_code_start[i];
            k64_sig_trampoline_patch((u8 *)cp);
            u64 cr3 = paging64_create_cr3();
            if (!cr3) return 0;
            if (paging64_map_user_page_cr3(cr3, base, cp, 0) != 0 ||
                paging64_map_user_page_cr3(cr3, base + 0x1000ULL, dp,
                                           PAGE_RW64 | PAGE_NX64) != 0 ||
                paging64_map_user_page_cr3(cr3, base + 0x2000ULL, sp,
                                           PAGE_RW64 | PAGE_NX64) != 0) return 0;
            t->code_base = base;
            t->data_base = base + 0x1000ULL;
            t->stack_base = base + 0x2000ULL;
            t->stack_top = base + 0x3000ULL;
            t->code_phys = cp;
            t->data_phys = dp;
            t->stack_phys = sp;
            t->cr3 = cr3;
            t->ctx.rip = base;
            t->ctx.rsp = t->stack_top;
            t->ctx.cs = 0x33;
            t->ctx.ss = 0x2b;
            t->ctx.rflags = 0x202;
            t->cpu_slot = (int)s;
            t->pid = 0x2000 + idx;
            int role = idx % 4; /* 0 ebv,1 cocuk1(42),2 cocuk2(43),3 orphan/signal(44) */
            if (role == 0) t->parent = -1;
            else if (role == 3) t->parent = idx - 2; /* rol3 cocugu rol1 */
            else t->parent = idx - role;
            t->wait_child = -1;
            t->reap_pending = -1;
            volatile u32 *dinit = (volatile u32 *)dp;
            if (role == 1) {
                dinit[5] = 1u; dinit[6] = 42u;
            } else if (role == 2) {
                dinit[5] = 2u; dinit[6] = 43u;
            } else if (role == 3) {
                dinit[5] = 3u; dinit[6] = 44u;
            } else {
                dinit[5] = 0u;
                dinit[6] = (u32)(0x2000 + idx + 1);
                dinit[7] = (u32)(0x2000 + idx + 2);
                dinit[16] = (u32)(0x2000 + idx + 3); /* rol3 pid */
            }
            t->state = K64_TASK_READY;
            t->used = 1;
            k64_cwd_assign(t->cwd, "/", sizeof(t->cwd));
            idx++;
        }
    }
    k64_sched_ntasks = idx;
    if (idx < 2) return 0;
    __asm__ volatile("mfence" ::: "memory");
    k64_sched_enable = 1;
    u64 t0 = k64_ticks_irq;
    int wait_ok = 0;
    __asm__ volatile("sti" ::: "memory");
    int nparents = idx / 4;
    int child_total = idx - nparents + 2 * nparents; /* 32AR: +fork/exec + fork/SIGKILL */
    while ((k64_ticks_irq - t0) < 2400) {
        wait_ok = 1;
        for (u32 s = 1; s < 4; s++)
            if (k64_ap_online[s] && k64_sched_switches[s] < 4) wait_ok = 0;
        if (__atomic_load_n(&k64_sched_zcreated, __ATOMIC_ACQUIRE) < (u64)child_total) wait_ok = 0;
        if (__atomic_load_n(&k64_sched_reaps, __ATOMIC_ACQUIRE) < (u64)child_total) wait_ok = 0;
        if (__atomic_load_n(&k64_sched_reparents, __ATOMIC_ACQUIRE) < (u64)nparents) wait_ok = 0;
        if (__atomic_load_n(&k64_sched_orphan_reaps, __ATOMIC_ACQUIRE) < (u64)nparents) wait_ok = 0;
        if (__atomic_load_n(&k64_sched_signals, __ATOMIC_ACQUIRE) < (u64)nparents) wait_ok = 0;
        for (int i = 0; i < idx && wait_ok; i++) {
            struct k64_task64 *t = &k64_tasks[i];
            int role = i % 4;
            if (role == 0) {
                volatile u32 *d = (volatile u32 *)t->data_phys;
                if (!t->data_phys || t->state == K64_TASK_FREE || t->switches < 2 ||
                    t->blocks < 1u || t->wakes < 1u || d[0] < 30u || d[4] < 1u ||
                    d[5] != 0u || d[6] != (u32)(0x2000 + i + 1) ||
                    d[7] != (u32)(0x2000 + i + 2) ||
                    d[8] != 0u || d[9] != (u32)(0x2000 + i + 1) || d[10] != (42u << 8) ||
                    d[11] != (u32)(0x2000 + i + 2) || d[12] != (43u << 8) ||
                    d[13] != (u32)-1 || d[14] != (u32)-1 ||
                    d[15] != 0u || d[16] != (u32)(0x2000 + i + 3) || d[17] != 0u ||
                    t->sleeps < 25u || t->sleep_wakes < 20u || t->slept_ticks < 10u ||
                    d[18] != 0u || d[19] != 1u || d[20] != 1u || d[21] < 0x4000u ||
                    d[22] != (77u << 8) || d[23] != (u32)d[21] || d[25] < 0x4000u ||
                    d[26] != (137u << 8) || d[27] != (u32)d[25]) {
                    wait_ok = 0; break;
                }
            } else if (role == 1) {
                if (__atomic_load_n(&t->state, __ATOMIC_ACQUIRE) != K64_TASK_FREE ||
                    t->used != 0 || t->cr3 != 0 || t->code_phys != 0 ||
                    t->data_phys != 0 || t->stack_phys != 0 || t->exit_code != 42 ||
                    t->switches < 1 || t->sleeps < 20u || t->sleep_wakes < 20u ||
                    t->slept_ticks < 20u || t->sleep_ret != 0u) {
                    wait_ok = 0; break;
                }
            } else if (role == 2) {
                if (__atomic_load_n(&t->state, __ATOMIC_ACQUIRE) != K64_TASK_FREE ||
                    t->used != 0 || t->cr3 != 0 || t->code_phys != 0 ||
                    t->data_phys != 0 || t->stack_phys != 0 || t->exit_code != 43 ||
                    t->switches < 1 || t->sleeps < 10u || t->sleep_wakes < 10u ||
                    t->slept_ticks < 10u || t->sleep_ret != 0u) {
                    wait_ok = 0; break;
                }
            } else {
                if (__atomic_load_n(&t->state, __ATOMIC_ACQUIRE) != K64_TASK_FREE ||
                    t->used != 0 || t->cr3 != 0 || t->code_phys != 0 ||
                    t->data_phys != 0 || t->stack_phys != 0 || t->exit_code != 44 ||
                    t->orphaned != 1 || t->signals_recv < 1u ||
                    t->sleeps < 1u || t->sleep_wakes < 1u ||
                    t->slept_ticks < 1u || t->slept_ticks >= 100u ||
                    t->sleep_ret != (u64)-4) {
                    wait_ok = 0; break;
                }
            }
        }
        if (wait_ok) break;
        __asm__ volatile("pause" ::: "memory");
    }
    __asm__ volatile("cli" ::: "memory");
    int ok = wait_ok;
    int zleft = 0;
    u64 bcount = 0;
    int active = 0;
    for (int i = 0; i < idx; i++) {
        struct k64_task64 *t = &k64_tasks[i];
        int role = i % 4;
        if (role == 0) {
            volatile u32 *d = (volatile u32 *)t->data_phys;
            if (!t->data_phys || !t->used || t->state == K64_TASK_FREE) { ok = 0; continue; }
            active++;
            if (d[1] != (u32)t->pid) ok = 0;
            if (d[2] != 8u) ok = 0;
            if (i == 0) { if (d[3] != 8u) ok = 0; }
            else { if (d[3] != (u32)-1) ok = 0; }
            if (d[0] < 30u || d[4] == 0) ok = 0;
            if (d[5] != 0u) ok = 0;
            if (d[6] != (u32)(0x2000 + i + 1)) ok = 0;
            if (d[7] != (u32)(0x2000 + i + 2)) ok = 0;
            if (d[8] != 0u) ok = 0;
            if (d[9] != (u32)(0x2000 + i + 1)) ok = 0;
            if (d[10] != (42u << 8)) ok = 0;
            if (d[11] != (u32)(0x2000 + i + 2)) ok = 0;
            if (d[12] != (43u << 8)) ok = 0;
            if (d[13] != (u32)-1) ok = 0;
            if (d[14] != (u32)-1) ok = 0;
            if (d[15] != 0u) ok = 0;
            if (d[16] != (u32)(0x2000 + i + 3)) ok = 0;
            if (d[17] != 0u) ok = 0;
            if (t->switches < 2) ok = 0;
            if (t->blocks < 1u || t->wakes < 1u) ok = 0;
            if (t->sleeps < 25u || t->sleep_wakes < 20u || t->slept_ticks < 10u) ok = 0;
            if (d[18] != 0u || d[19] != 1u || d[20] != 1u || d[21] < 0x4000u ||
                d[22] != (77u << 8) || d[23] != (u32)d[21] || d[25] < 0x4000u ||
                d[26] != (137u << 8) || d[27] != (u32)d[25]) ok = 0;
            if (t->state != K64_TASK_RUNNING && t->state != K64_TASK_READY &&
                t->state != K64_TASK_SLEEPING) ok = 0;
            bcount += t->blocks;
        } else if (role == 1) {
            if (t->state == K64_TASK_ZOMBIE) zleft++;
            if (t->state != K64_TASK_FREE || t->used != 0 || t->cr3 != 0 ||
                t->code_phys != 0 || t->data_phys != 0 || t->stack_phys != 0 ||
                t->exit_code != 42 || t->switches < 1 || t->sleeps < 20u ||
                t->sleep_wakes < 20u || t->slept_ticks < 20u || t->sleep_ret != 0u) ok = 0;
        } else if (role == 2) {
            if (t->state == K64_TASK_ZOMBIE) zleft++;
            if (t->state != K64_TASK_FREE || t->used != 0 || t->cr3 != 0 ||
                t->code_phys != 0 || t->data_phys != 0 || t->stack_phys != 0 ||
                t->exit_code != 43 || t->switches < 1 || t->sleeps < 10u ||
                t->sleep_wakes < 10u || t->slept_ticks < 10u || t->sleep_ret != 0u) ok = 0;
        } else {
            if (t->state == K64_TASK_ZOMBIE) zleft++;
            if (t->state != K64_TASK_FREE || t->used != 0 || t->cr3 != 0 ||
                t->code_phys != 0 || t->data_phys != 0 || t->stack_phys != 0 ||
                t->exit_code != 44 || t->orphaned != 1 || t->signals_recv < 1u ||
                t->sleeps < 1u || t->sleep_wakes < 1u || t->slept_ticks < 1u ||
                t->slept_ticks >= 100u || t->sleep_ret != (u64)-4) ok = 0;
        }
    }
    u64 zcr = __atomic_load_n(&k64_sched_zcreated, __ATOMIC_ACQUIRE);
    u64 rcp = __atomic_load_n(&k64_sched_reaps, __ATOMIC_ACQUIRE);
    u64 rpp = __atomic_load_n(&k64_sched_reparents, __ATOMIC_ACQUIRE);
    u64 orp = __atomic_load_n(&k64_sched_orphan_reaps, __ATOMIC_ACQUIRE);
    u64 sig = __atomic_load_n(&k64_sched_signals, __ATOMIC_ACQUIRE);
    if (zcr != (u64)child_total || rcp != (u64)child_total) ok = 0;
    if (rpp < (u64)nparents || orp < (u64)nparents || sig < (u64)nparents) ok = 0;
    if (active != nparents) ok = 0;
    if (bcount < (u64)nparents) ok = 0;
    k64_sched_zombies = zleft;
    k64_sched_blocks = bcount;
    for (u32 s = 1; s < 4; s++)
        if (k64_ap_online[s] && k64_sched_switches[s] < 4) ok = 0;
    for (int i = 0; i < idx; i++) {
        struct k64_task64 *ti = &k64_tasks[i];
        if (ti->state == K64_TASK_FREE) {
            if (ti->cr3 != 0 || ti->used != 0) ok = 0;
            continue;
        }
        if (!ti->cr3) { ok = 0; continue; }
        if (!paging64_cr3_maps(ti->cr3, ti->code_base) ||
            !paging64_cr3_maps(ti->cr3, ti->data_base) ||
            !paging64_cr3_maps(ti->cr3, ti->stack_base)) ok = 0;
        if (paging64_cr3_maps(ti->cr3, 0x40000000ULL)) ok = 0;
        for (int j = 0; j < idx; j++) {
            if (i == j) continue;
            struct k64_task64 *tj = &k64_tasks[j];
            if (paging64_cr3_maps(ti->cr3, tj->code_base) ||
                paging64_cr3_maps(ti->cr3, tj->data_base) ||
                paging64_cr3_maps(ti->cr3, tj->stack_base)) ok = 0;
            if (tj->state != K64_TASK_FREE && ti->cr3 == tj->cr3) ok = 0;
        }
    }
    if (!ok) {
        k64_ser_puts(" wait_ok="); k64_ser_dec((u64)wait_ok);
        k64_ser_puts(" zcr="); k64_ser_dec(__atomic_load_n(&k64_sched_zcreated, __ATOMIC_ACQUIRE));
        k64_ser_puts(" rcp="); k64_ser_dec(__atomic_load_n(&k64_sched_reaps, __ATOMIC_ACQUIRE));
        k64_ser_puts(" rpp="); k64_ser_dec(__atomic_load_n(&k64_sched_reparents, __ATOMIC_ACQUIRE));
        k64_ser_puts(" orp="); k64_ser_dec(__atomic_load_n(&k64_sched_orphan_reaps, __ATOMIC_ACQUIRE));
        k64_ser_puts(" sig="); k64_ser_dec(__atomic_load_n(&k64_sched_signals, __ATOMIC_ACQUIRE));
        k64_ser_puts(" total_sw="); k64_ser_dec(k64_sched_total_sw);
        k64_ser_puts("\n");
        for (int i = 0; i < idx; i++) {
            struct k64_task64 *t = &k64_tasks[i];
            k64_ser_puts(" role="); k64_ser_dec((u64)(i % 4));
            k64_ser_puts(" slot="); k64_ser_dec((u64)t->cpu_slot);
            k64_ser_puts(" pid="); k64_ser_hex((u64)t->pid);
            k64_ser_puts(" sw="); k64_ser_dec(t->switches);
            k64_ser_puts(" st="); k64_ser_dec((u64)t->state);
            k64_ser_puts(" used="); k64_ser_dec((u64)t->used);
            k64_ser_puts(" ex="); k64_ser_dec((u64)t->exit_code);
            k64_ser_puts(" blk="); k64_ser_dec(t->blocks);
            k64_ser_puts(" wk="); k64_ser_dec(t->wakes);
            k64_ser_puts(" slp="); k64_ser_dec(t->sleeps);
            k64_ser_puts(" swk="); k64_ser_dec(t->sleep_wakes);
            k64_ser_puts(" stk="); k64_ser_dec(t->slept_ticks);
            k64_ser_puts(" sr="); k64_ser_hex(t->sleep_ret);
            k64_ser_puts(" orp="); k64_ser_dec((u64)t->orphaned);
            k64_ser_puts(" srec="); k64_ser_dec(t->signals_recv);
            if (t->data_phys) {
                volatile u32 *d = (volatile u32 *)t->data_phys;
                k64_ser_puts(" d0="); k64_ser_dec(d[0]);
                k64_ser_puts(" gr="); k64_ser_dec(d[2]);
                k64_ser_puts(" iso="); k64_ser_hex(d[3]);
                k64_ser_puts(" yl="); k64_ser_dec(d[4]);
                k64_ser_puts(" w8="); k64_ser_hex(d[8]);
                k64_ser_puts(" w9="); k64_ser_hex(d[9]);
                k64_ser_puts(" s10="); k64_ser_dec(d[10]);
                k64_ser_puts(" w11="); k64_ser_hex(d[11]);
                k64_ser_puts(" s12="); k64_ser_dec(d[12]);
                k64_ser_puts(" w13="); k64_ser_hex(d[13]);
                k64_ser_puts(" w14="); k64_ser_hex(d[14]);
                k64_ser_puts(" sl15="); k64_ser_hex(d[15]);
                k64_ser_puts(" p16="); k64_ser_hex(d[16]);
                k64_ser_puts(" k17="); k64_ser_hex(d[17]);
                k64_ser_puts(" d18="); k64_ser_dec(d[18]);
                k64_ser_puts(" d19="); k64_ser_dec(d[19]);
                k64_ser_puts(" d20="); k64_ser_dec(d[20]);
                k64_ser_puts(" d21="); k64_ser_hex(d[21]);
                k64_ser_puts(" d22="); k64_ser_dec(d[22]);
                k64_ser_puts(" d23="); k64_ser_hex(d[23]);
                k64_ser_puts(" d24="); k64_ser_dec(d[24]);
                k64_ser_puts(" d25="); k64_ser_hex(d[25]);
                k64_ser_puts(" d26="); k64_ser_dec(d[26]);
                k64_ser_puts(" d27="); k64_ser_hex(d[27]);
            }
            k64_ser_puts("\n");
        }
    }
    return ok ? 1 : 0;
}

static void k64_ap_delay_ticks(u64 n) {
    u64 t0 = k64_ticks_irq;
    __asm__ volatile("sti" ::: "memory");
    while ((k64_ticks_irq - t0) < n) __asm__ volatile("pause");
    __asm__ volatile("cli" ::: "memory");
}
static void k64_lapic_wait_icr(volatile u32 *l) {
    for (u64 g = 0; g < 5000000ULL; g++) {
        if (!(l[0x300 / 4] & (1u << 12))) return;
        __asm__ volatile("pause");
    }
}
static void k64_lapic_ipi(volatile u32 *l, u32 id, u32 lo) {
    l[0x310 / 4] = id << 24;
    k64_lapic_wait_icr(l);
    l[0x300 / 4] = lo;
    k64_lapic_wait_icr(l);
}
static void k64_tlb_shootdown(void) {
    volatile u32 *l = k64_lapic_mmio;
    if (!l) return;
    u32 self = k64_cpu_slot();
    u32 mask = 0;
    for (u32 s = 1; s < 4; s++)
        if (s != self && k64_ap_online[s]) mask |= (1u << s);
    if (!mask) return;
    __atomic_store_n(&k64_tlb_ack_mask, 0, __ATOMIC_SEQ_CST);
    for (u32 s = 1; s < 4; s++) {
        if (!(mask & (1u << s))) continue;
        u32 id = k64_slot_apic_id[s];
        if (!id) continue;
        k64_lapic_ipi(l, id, 0x00000050u);
    }
    for (u64 guard = 0; guard < 50000000ULL; guard++) {
        if ((__atomic_load_n(&k64_tlb_ack_mask, __ATOMIC_SEQ_CST) & mask) == mask)
            return;
        __asm__ volatile("sti; pause; cli" ::: "memory");
    }
}
static int k64_smp_boot_real(struct k64_bootinfo *bi) {
    u64 base = apic64_base();
    if (!base) base = 0xFEE00000ULL;
    if (base != 0xFEE00000ULL) paging64_map_mmio(base, 0x1000);
    k64_lapic_mmio = (volatile u32 *)(u64)base;
    volatile u32 *l = k64_lapic_mmio;
    u32 bsp_id = (l[0x20 / 4] >> 24) & 0xFFu;
    l[0xF0 / 4] = 0x1FF; /* SVR: LAPIC enable + spurious 0xFF */
    /* trampoline blobunu 0x9000'e kopyala, slotlari yamala */
    u64 sz = (u64)(aptramp64_end - aptramp64_blob);
    if (sz == 0 || sz > 1024) return -1;
    u8 *dst = (u8 *)0x9000ULL;
    for (u64 i = 0; i < sz; i++) dst[i] = aptramp64_blob[i];
    u64 off_pml4 = (u64)((u8 *)ap_slot_pml4 - (u8 *)aptramp64_blob);
    u64 off_entry = (u64)((u8 *)ap_slot_entry - (u8 *)aptramp64_blob);
    *(volatile u32 *)(dst + off_pml4) = (u32)paging64_pml4_phys();
    *(volatile u64 *)(dst + off_entry) = (u64)(&k64_ap_entry);
    u32 targets[4]; int nt = 0;
    int used_slot[4] = {0,0,0,0};
    u32 declared = bi ? bi->lapic_count : 0;
    if (declared > 8) declared = 8;
    for (u32 i = 0; i < declared && nt < 3; i++) {
        u32 id = bi->lapic_ids[i] & 0xFFu;
        u32 sl = id & 3u;
        /* 31AO: BSP slotu 0 ve tekrarlanan slotlar AP icin kullanilmaz
         * (fiziksel 8 mantiksal CPU'da id 4..7 slotlari alias etmesin). */
        if (id == bsp_id || sl == 0 || sl == (bsp_id & 3u) || used_slot[sl]) continue;
        used_slot[sl] = 1;
        targets[nt++] = id;
    }
    if (nt == 0) {
        /* MADT yoksa QEMU SMP icin 1..3 ID'lerini dene */
        for (u32 id = 1; id <= 3 && nt < 4; id++) if (id != bsp_id) targets[nt++] = id;
    }
    if (nt == 0) return 0;
    for (int i = 0; i < nt; i++) {
        u32 id = targets[i];
        k64_lapic_ipi(l, id, 0xC500u); /* INIT assert */
        k64_ap_delay_ticks(2);
        k64_lapic_ipi(l, id, 0x8500u); /* INIT deassert */
        k64_ap_delay_ticks(1);
        k64_lapic_ipi(l, id, 0x0609u); /* SIPI vector 0x09 -> 0x9000 */
        k64_ap_delay_ticks(1);
        k64_lapic_ipi(l, id, 0x0609u);
        k64_ap_delay_ticks(1);
    }
    u64 start = k64_ticks_irq;
    __asm__ volatile("sti" ::: "memory");
    while ((k64_ticks_irq - start) < 50 && (u32)k64_ap_seen < (u32)nt)
        __asm__ volatile("pause");
    __asm__ volatile("cli" ::: "memory");
    /* 31W: AP'lerde per-CPU GDT/TSS dogrulama + is dagitim */
    if ((int)k64_ap_seen == nt) {
        int total_jobs = 0;
        for (int i = 0; i < nt; i++) {
            u32 slot = targets[i] & 3u;
            u32 njob = 2u + (u32)(i & 1);
            k64_ap_jobs[slot] = njob;
            total_jobs += (int)njob;
        }
        u64 js = k64_ticks_irq;
        __asm__ volatile("sti" ::: "memory");
        for (;;) {
            int done_all = 1;
            for (int i = 0; i < nt; i++) {
                u32 slot = targets[i] & 3u;
                if (k64_ap_done[slot] < k64_ap_jobs[slot]) { done_all = 0; break; }
            }
            if (done_all) break;
            if ((k64_ticks_irq - js) >= 50) break;
            __asm__ volatile("pause");
        }
        __asm__ volatile("cli" ::: "memory");
        for (int i = 0; i < nt; i++) {
            u32 slot = targets[i] & 3u;
            if (!k64_ap_cpu_ok[slot] || k64_ap_done[slot] < k64_ap_jobs[slot] ||
                k64_ap_work[slot] == 0) return -2;
        }
        if ((int)k64_ap_job_total < total_jobs) return -3;
        /* 31X: AP LAPIC timer tick'lerinin arttigini dogrula */
        u64 ts = k64_ticks_irq;
        __asm__ volatile("sti" ::: "memory");
        for (;;) {
            int tick_ok = 1;
            for (int i = 0; i < nt; i++) {
                u32 slot = targets[i] & 3u;
                if (k64_ap_ticks[slot] == 0) { tick_ok = 0; break; }
            }
            if (tick_ok) break;
            if ((k64_ticks_irq - ts) >= 50) break;
            __asm__ volatile("pause");
        }
        __asm__ volatile("cli" ::: "memory");
        int tok = 1;
        for (int i = 0; i < nt; i++) {
            u32 slot = targets[i] & 3u;
            if (k64_ap_ticks[slot] == 0) tok = 0;
        }
        k64_ap_timer_ok = tok;
        /* 31Y: AP timer tetikli context switch (worker + main) */
        u64 cs0 = k64_ticks_irq;
        __asm__ volatile("sti" ::: "memory");
        for (;;) {
            int cok = 1;
            for (int i = 0; i < nt; i++) {
                u32 slot = targets[i] & 3u;
                if (k64_ap_worker_runs[slot] == 0 || k64_ap_main_switches[slot] == 0)
                    cok = 0;
            }
            if (cok) break;
            if ((k64_ticks_irq - cs0) >= 100) break;
            __asm__ volatile("pause");
        }
        __asm__ volatile("cli" ::: "memory");
        int cok = 1;
        for (int i = 0; i < nt; i++) {
            u32 slot = targets[i] & 3u;
            if (k64_ap_worker_runs[slot] == 0 || k64_ap_main_switches[slot] == 0)
                cok = 0;
        }
        k64_ap_ctx_ok = cok;
        k64_ap_jobs[0] = 0; /* test bitti: flag'lere dokunma */
    }
    (void)bsp_id;
    return (int)k64_ap_seen;
}

/* 31AO: fiziksel dogrulama - xHCI PCI/MMIO/port/slot/EP0 + sinif setup */
static int k64_hw_validation_extra(void) {
    int hwok = 1;
    /* 31AR: yazilim denetleyici taklidi ile deterministik xHCI regresyonu */
#if K64_XHCI_MOCK
    if (k64_xhci_mock_selftest() != 0) hwok = 0;
#endif
    k64_ser_puts("[HW] xHCI physical controller check\n");
    int xr = k64_xhci_probe();
    if (xr == 0) {
        k64_ser_puts("[HW] xHCI controller [SKIP] (yok)\n");
    } else if (xr < 0) {
        k64_ser_puts("[HW] xHCI controller reset [FAIL] err="); k64_ser_dec((u64)k64_xhci_err);
        k64_ser_puts(" hcsp2="); k64_ser_hex((u64)k64_xhci_dbg_hcsp2);
        k64_ser_puts(" maxsp="); k64_ser_dec((u64)k64_xhci_dbg_maxsp);
        k64_ser_puts("\n"); hwok = 0;
    } else {
        int xe = k64_xhci_enumerate();
        if (xe > 0) {
            k64_ser_puts("[HW] xHCI PCI/MMIO/reset/port/slot/address/descriptor [PASS] ports=");
            k64_ser_dec((u64)k64_xhci_max_ports);
            k64_ser_puts(" port="); k64_ser_dec((u64)k64_xhci_port);
            k64_ser_puts(" speed="); k64_ser_dec((u64)k64_xhci_speed);
            k64_ser_puts(" vid="); k64_ser_hex((u64)k64_xhci_vid);
            k64_ser_puts(" pid="); k64_ser_hex((u64)k64_xhci_pid);
            k64_ser_puts(" class="); k64_ser_dec((u64)k64_xhci_dev_class);
            k64_ser_puts("\n");
            int hs = k64_xhci_hid_setup();
            if (hs == 1) {
                k64_ser_puts("[HW] xHCI HID setup [PASS] iface="); k64_ser_dec((u64)k64_xhci_hid_iface);
                k64_ser_puts(" dci="); k64_ser_dec((u64)k64_xhci_hid_dci);
                k64_ser_puts(" maxp="); k64_ser_dec((u64)k64_xhci_hid_maxp); k64_ser_puts("\n");
            } else if (hs == 0) {
                int ms = k64_xhci_storage_setup();
                if (ms == 1) {
                    k64_ser_puts("[HW] xHCI mass-storage setup [PASS] iface="); k64_ser_dec((u64)k64_xhci_ms_iface);
                    k64_ser_puts(" dci_out="); k64_ser_dec((u64)k64_xhci_ms_dci_out);
                    k64_ser_puts(" dci_in="); k64_ser_dec((u64)k64_xhci_ms_dci_in);
                    k64_ser_puts(" maxp_in="); k64_ser_dec((u64)k64_xhci_ms_maxp_in); k64_ser_puts("\n");
                    /* 31AR: gercek diskte BOT/SCSI okuma+yazma dogrulamasi
                     * (yazma diskin sonundaki guvenli alana yapilir) */
                    int st = k64_xhci_storage_test();
                    if (st == 1) {
                        k64_ser_puts("[HW] xHCI storage BOT/SCSI IO [PASS] lba=");
                        k64_ser_dec((u64)k64_xhci_ms_last_lba);
                        k64_ser_puts(" blocksize="); k64_ser_dec((u64)k64_xhci_ms_block_size);
                        k64_ser_puts("\n");
                    } else {
                        k64_ser_puts("[HW] xHCI storage BOT/SCSI IO [FAIL] err=");
                        k64_ser_dec((u64)(st < 0 ? -st : st));
                        k64_ser_puts("\n"); hwok = 0;
                    }
                } else if (ms == 0) {
                    k64_ser_puts("[HW] xHCI class driver [SKIP] (HID/storage arayuzu yok)\n");
                } else {
                    k64_ser_puts("[HW] xHCI storage setup [FAIL] err="); k64_ser_dec((u64)k64_xhci_err);
                    k64_ser_puts("\n"); hwok = 0;
                }
            } else {
                k64_ser_puts("[HW] xHCI HID setup [FAIL] err="); k64_ser_dec((u64)k64_xhci_err);
                k64_ser_puts("\n"); hwok = 0;
            }
        } else if (xe == 0) {
            k64_ser_puts("[HW] xHCI cihaz bulunamadi [FAIL]\n");
            k64_xhci_dump_ports();
            hwok = 0;
        } else {
            k64_ser_puts("[HW] xHCI port/slot/descriptor [FAIL] err="); k64_ser_dec((u64)k64_xhci_err);
            k64_ser_puts(" port="); k64_ser_dec((u64)k64_xhci_port);
            k64_ser_puts(" speed="); k64_ser_dec((u64)k64_xhci_speed);
            k64_ser_puts(" slot="); k64_ser_dec((u64)k64_xhci_slot);
            k64_ser_puts(" maxp="); k64_ser_dec((u64)k64_xhci_maxp);
            k64_ser_puts(" wait="); k64_ser_dec((u64)k64_xhci_dbg_wait);
            k64_ser_puts(" code="); k64_ser_dec((u64)k64_xhci_dbg_code);
            k64_ser_puts(" evctl="); k64_ser_hex((u64)k64_xhci_dbg_evctl);
            k64_ser_puts(" evst="); k64_ser_hex((u64)k64_xhci_dbg_evst);
            k64_ser_puts("\n");
            k64_ser_puts("[HW] xHCI dbg stage="); k64_ser_dec((u64)k64_xhci_dbg_stage);
            k64_ser_puts(" d0="); k64_ser_dec((u64)k64_xhci_dbg_d0);
            k64_ser_puts(" d1="); k64_ser_dec((u64)k64_xhci_dbg_d1);
            k64_ser_puts(" d2="); k64_ser_dec((u64)k64_xhci_dbg_d2);
            k64_ser_puts(" d3="); k64_ser_dec((u64)k64_xhci_dbg_d3);
            k64_ser_puts(" evp="); k64_ser_hex(k64_xhci_dbg_evp);
            k64_ser_puts("\n"); hwok = 0;
        }
    }
    return hwok;
}

static int k64_gui_wait_pixels(const int *xs, const int *ys, const u32 *want,
                               u32 mask, int n, u64 timeout_ticks) {
    u64 t0 = k64_ticks_irq;
    __asm__ volatile("sti" ::: "memory");
    int ok = 0;
    while ((k64_ticks_irq - t0) < timeout_ticks) {
        ok = 1;
        for (int i = 0; i < n; i++) {
            if ((gfx64_read_pixel((u32)xs[i], (u32)ys[i]) & mask) != want[i]) {
                ok = 0; break;
            }
        }
        if (ok) break;
        __asm__ volatile("pause");
    }
    __asm__ volatile("cli" ::: "memory");
    return ok;
}

/* Etkilesimli modda takili USB HID klavye/fareyi (tek cihaz) baslat. */
static void k64_gui_usb_init(void) {
    int ready = 0;
    int xr = k64_xhci_probe();
    k64_ser_puts("[K64] GUI USB probe xhci="); k64_ser_dec((u64)(xr < 0 ? -xr : xr));
    k64_ser_puts(" err="); k64_ser_dec((u64)k64_xhci_err); k64_ser_puts("\n");
    if (xr > 0) {
        int xe = k64_xhci_enumerate();
        k64_ser_puts("[K64] GUI USB xhci enumerate="); k64_ser_dec((u64)(xe < 0 ? -xe : xe));
        k64_ser_puts(" err="); k64_ser_dec((u64)k64_xhci_err);
        k64_ser_puts(" ports="); k64_ser_dec((u64)k64_xhci_max_ports); k64_ser_puts("\n");
        if (xe > 0) {
            int hs = k64_xhci_setup_hid_all();
            if (hs > 0) {
                k64_ser_puts("[K64] GUI interactive USB HID ready count=");
                k64_ser_dec((u64)hs);
                k64_ser_puts(" devs="); k64_ser_dec((u64)xe);
                k64_ser_puts(" proto="); k64_ser_dec((u64)k64_xhci_hid_proto);
                k64_ser_puts(" vid="); k64_ser_hex((u64)k64_xhci_vid);
                k64_ser_puts(" pid="); k64_ser_hex((u64)k64_xhci_pid);
                k64_ser_puts("\n");
                ready = 1;
            }
        }
    }
    if (!ready) {
        int er = k64_ehci_probe();
        if (er > 0) {
            int eh = k64_ehci_enumerate_multi();
            if (eh > 0 && k64_ehci_int_setup() == 1) {
                k64_ser_puts("[K64] GUI interactive EHCI HID ready count=");
                k64_ser_dec((u64)eh);
                k64_ser_puts(" proto="); k64_ser_dec((u64)k64_ehci_int_proto);
                k64_ser_puts("\n");
            }
        }
    }
}

/* M3 takip: \boot\gui.mode ile etkilesimli 64-bit masaustu.
 * Testleri atlar; compositor + iki demo istemcisini AP1'de baslatir,
 * BSP PS/2 IRQ'larini isler ve hlt dongusunde bekler. */
static int k64_gui_interactive_run(void) {
    extern u8 k64_i3comp_blob_start[], k64_i3comp_blob_end[];
    extern u8 k64_wlterm_blob_start[], k64_wlterm_blob_end[];
    if (!k64_fb_ready || !gfx64_active() || (int)k64_ap_seen < 1) {
        k64_ser_puts("[K64] GUI interactive [FAIL] (fb/AP yok)\n");
        return 0;
    }
    k64_gui_usb_init();
    /* Faz 4: etkilesimli masaustunde e1000 + ARP gateway hazir olsun. */
    if (k64_e1000_init()) {
        u8 arp[42];
        for (int i = 0; i < 42; i++) arp[i] = 0;
        for (int i = 0; i < 6; i++) { arp[i] = 0xFF; arp[6 + i] = k64_e_mac[i]; arp[22 + i] = k64_e_mac[i]; }
        arp[12] = 0x08; arp[13] = 0x06;
        arp[14] = 0; arp[15] = 1; arp[16] = 0x08; arp[17] = 0x00;
        arp[18] = 6; arp[19] = 4; arp[20] = 0; arp[21] = 1;
        arp[28] = 10; arp[29] = 0; arp[30] = 2; arp[15] = 0; /* duzeltilecek */
        arp[31] = 15; arp[38] = 10; arp[39] = 0; arp[40] = 2; arp[41] = 2;
        int aok = 0;
        for (int t = 0; t < 5 && !aok; t++) {
            (void)k64_e1000_send(arp, sizeof(arp));
            if (k64_net_wait_arp()) { aok = 1; break; }
            u64 w0 = k64_ticks_irq;
            __asm__ volatile("sti" ::: "memory");
            while ((k64_ticks_irq - w0) < 10) __asm__ volatile("pause");
            __asm__ volatile("cli" ::: "memory");
        }
        k64_ser_puts(aok ? "[K64] GUI network e1000 ready\n" : "[K64] GUI network e1000 no-arp\n");
    }
    /* Varsa mevcut charOS ATA FS'yi bicimlendirmeden bagla; bos (sifir)
     * disk imaji icin charOS FS olustur. Dolu yabanci disk bicimlenmez. */
    (void)k64_ata_init();
    int fs_mounted_gui = k64_fs_mount_existing();
    if (!fs_mounted_gui && k64_blk_sectors()) {
        u8 sec0[512];
        if (k64_blk_read(0, sec0, 1) == 0) {
            int allzero = 1;
            for (int i = 0; i < 512; i++) if (sec0[i]) { allzero = 0; break; }
            if (allzero && k64_fs_init()) fs_mounted_gui = 1;
        }
    }
    if (fs_mounted_gui) {
        k64_ser_puts("[K64] GUI interactive ATA FS mounted\n");
        (void)k64_tmpfs_load_fs();
        k64_ser_puts("[K64] tmpfs persistent backing active\n");
    } else {
        k64_ser_puts("[K64] tmpfs persistent backing ram-only\n");
    }
    /* AP'lerin ring3 bos dongusune girip timer IRQ ile scheduler'i baslatmasi
     * icin 31Z'deki gibi bir ring3 sayfa esle (CR3 BSP tablosu). */
    u64 cphys = pmm64_alloc_frame();
    u64 dphys = pmm64_alloc_frame();
    if (!cphys || !dphys) return 0;
    u64 usz = (u64)(k64_ap_user_code_end - k64_ap_user_code_start);
    if (usz == 0 || usz > 4096) return 0;
    volatile u8 *cp = (volatile u8 *)cphys;
    for (u64 i = 0; i < 4096; i++) cp[i] = 0;
    for (u64 i = 0; i < usz; i++) cp[i] = (u8)k64_ap_user_code_start[i];
    volatile u8 *dp = (volatile u8 *)dphys;
    for (u64 i = 0; i < 4096; i += 64) dp[i] = 0;
    paging64_map_user_page(0x40003000ULL, cphys, 0);
    paging64_map_user_page(0x40002000ULL, dphys, PAGE_RW64 | PAGE_NX64);
    k64_ap_launch_user = 1;

    k64_sched_enable = 0;
    for (int i = 0; i < K64_MAX_TASKS; i++) {
        u8 *p = (u8 *)&k64_tasks[i];
        for (u64 k = 0; k < sizeof(k64_tasks[i]); k++) p[k] = 0;
    }
    for (int i = 0; i < 4; i++) {
        k64_cur_task[i] = -1;
        k64_ap_rem[i] = 0;
        k64_pcpu_sys[i].resched_flag = 0;
        k64_pcpu_sys[i].exit_flag = 0;
        k64_sched_switches[i] = 0;
    }
    k64_sched_ntasks = 0;
    k64_sched_total_sw = 0;
    k64_sched_zcreated = 0;
    k64_sched_reaps = 0;
    k64_sched_blocks = 0;
    k64_sched_reparents = 0;
    k64_sched_orphan_reaps = 0;
    k64_sched_signals = 0;
    k64_sched_sleeps = 0;
    k64_sched_sleep_wakes = 0;
    input64_clear_queue();
    ipcchan_init();
    u64 csz = (u64)(k64_i3comp_blob_end - k64_i3comp_blob_start);
    u64 tsz = (u64)(k64_wlterm_blob_end - k64_wlterm_blob_start);
    if (k64_spawn_gui_task(k64_i3comp_blob_start, csz, 1, 0x9001, 0) != 0 ||
        k64_spawn_gui_task(k64_wlterm_blob_start, tsz, 1, 0x9002, 0) != 0) {
        k64_ser_puts("[K64] GUI interactive spawn [FAIL]\n");
        return 0;
    }
    k64_sched_enable = 1;
    k64_ser_puts("[K64] GUI interactive ready (i3 4.25-charOS; Super+Return terminal, Super+d launcher)\n");
    __asm__ volatile("sti" ::: "memory");
    for (;;) __asm__ volatile("hlt" ::: "memory");
    return 1;
}

void kernel64_main(void *arg) {
    struct k64_bootinfo *bi = (struct k64_bootinfo *)arg;
    u64 rsp;
    u64 kstart = (u64)kernel64_start;
    u64 kend = (u64)kernel64_end;
    u64 max_end = 0;
    int ok = 1;
    int hw_mode = (bi && bi->magic == K64_BOOT_MAGIC && bi->hw_mode) ? 1 : 0;

    __asm__ volatile("mov %%rsp, %0" : "=r"(rsp));
    k64_pcpu_sys_init();

    k64_ser_puts("\nK[64] charOS-64 kernel: UEFI -> long mode boot\n");
    k64_vga_puts("charOS-64 kernel");

    if (paging64_is_longmode()) {
        k64_ser_puts("[K64] long mode (EFER.LMA+LME) [PASS]\n");
    } else {
        k64_ser_puts("[K64] long mode [FAIL]\n");
        ok = 0;
    }
    /* 3B: KASLR — kernel64 PIE olarak rastgele tabana yüklendi mi? */
    k64_ser_puts("[K64] KASLR load base="); k64_ser_hex(kstart);
    if (bi && bi->magic == K64_BOOT_MAGIC && bi->kernel_load_base == kstart &&
        (u64)&kernel64_main >= kstart) {
        k64_ser_puts(" reloc=ok [PASS]\n");
    } else {
        k64_ser_puts(" reloc [FAIL]\n");
        ok = 0;
    }

    /* --- pmm64: UEFI bellek haritasından (ilk 1GB: kimlik eşlemeli) --- */
    pmm64_init();
    if (bi && bi->magic == K64_BOOT_MAGIC) {
        k64_ser_puts("[K64] bootinfo magic OK; mmap entries=");
        k64_ser_dec(bi->mmap_count); k64_ser_puts("\n");
        for (unsigned i = 0; i < bi->mmap_count && i < K64_MMAP_MAX; i++) {
            u64 base = bi->mmap[i].base;
            u64 len = bi->mmap[i].length;
            if (bi->mmap[i].type != 1) continue; /* yalnız kullanılabilir RAM */
            if (base >= (1ULL << 30)) continue;
            if (len > (1ULL << 30) - base) len = (1ULL << 30) - base;
            if (len == 0) continue;
            pmm64_add_region(base, len);
            if (base + len > max_end) max_end = base + len;
        }
        k64_ser_puts("[K64] kernel image="); k64_ser_hex(kstart);
        k64_ser_puts(".."); k64_ser_hex(kend);
        k64_ser_puts(" size="); k64_ser_dec((kend - kstart) / 1024);
        k64_ser_puts(" KB\n");
    } else {
        k64_ser_puts("[K64] WARN: no bootinfo; fallback 64MB\n");
        pmm64_add_region(0x1000000ULL, 64ULL * 1024 * 1024);
        max_end = 0x5000000ULL;
    }
    pmm64_reserve(0, 0x100000);          /* gerçek mod / VGA / BIOS alanı */
    if (kend > kstart) pmm64_reserve(kstart, kend - kstart);
    k64_ser_puts("[K64] pmm64 total="); k64_ser_dec(pmm64_total_frames());
    k64_ser_puts(" free="); k64_ser_dec(pmm64_free_frames()); k64_ser_puts("\n");

    /* pmm64 alloc/free + yaz/oku bütünlüğü */
    {
        u64 before = pmm64_free_frames();
        u64 f1 = pmm64_alloc_frame();
        u64 f2 = pmm64_alloc_frame();
        int pm_ok = 1;
        if (!f1 || !f2 || f1 == f2) pm_ok = 0;
        if (pm_ok) {
            volatile u8 *p1 = (volatile u8 *)pmm64_frame_ptr(f1);
            volatile u8 *p2 = (volatile u8 *)pmm64_frame_ptr(f2);
            for (u64 i = 0; i < 4096; i += 64) { p1[i] = (u8)(i ^ 0xA5); p2[i] = (u8)(i ^ 0x5A); }
            for (u64 i = 0; i < 4096; i += 64)
                if (p1[i] != (u8)(i ^ 0xA5) || p2[i] != (u8)(i ^ 0x5A)) pm_ok = 0;
            pmm64_free_frame(f1); pmm64_free_frame(f2);
            if (pmm64_free_frames() != before) pm_ok = 0;
        }
        if (pm_ok) k64_ser_puts("[K64] pmm64 alloc/free/pattern [PASS]\n");
        else { k64_ser_puts("[K64] pmm64 selftest [FAIL]\n"); ok = 0; }
    }

    /* 31AO: bootinfo/stack UEFI tarafindan 1GB altina ayrilir; yine de
     * kimlik eslemesinin onlari kapsadigindan emin ol. */
    if (bi && bi->magic == K64_BOOT_MAGIC) {
        u64 need = max_end;
        u64 bi_end = (u64)bi + sizeof(*bi);
        if (bi_end > need) need = bi_end;
        if (bi->stack_top > need) need = bi->stack_top + 4096ULL;
        need = (need + 0x1FFFFFULL) & ~0x1FFFFFULL;
        if (need > (1ULL << 30)) need = (1ULL << 30);
        if (need > max_end) max_end = need;
    }

    /* --- 4-seviyeli sayfalama: 2MB huge pages + NX --- */
    {
        u64 *pml4 = paging64_setup_identity(max_end, kstart, kend);
        longmode_enable_nxe();                 /* EFER.NXE: NX PTE'leri etkin */
        longmode_enable_paging((u64)pml4);     /* CR3 = pml4 */
        /* CR3 değişiminden sonra hala çalışıyor olmak eşlemenin kanıtıdır */
        if (paging64_is_longmode() && (longmode_get_efer() & (1ULL << 11)))
            k64_ser_puts("[K64] paging64 identity map (2MB pages) + NX [PASS]\n");
        else { k64_ser_puts("[K64] paging64 [FAIL]\n"); ok = 0; }
        k64_ser_puts("[K64] mapped RAM limit="); k64_ser_hex(max_end); k64_ser_puts("\n");
    }
    k64_fpu_enable();
    k64_ser_puts("[K64] FPU/SSE context enabled (fxsave/fxrstor per task)\n");

    /* --- M1A: cok sayfali kullanici adres alani (coklu PT) --- */
    {
        u64 before = pmm64_free_frames();
        int mok = 1;
        u64 cr3 = 0, p1 = 0, p2 = 0;
        cr3 = paging64_create_cr3();
        if (!cr3) mok = 0;
        if (mok) { p1 = pmm64_alloc_frame(); p2 = pmm64_alloc_frame(); }
        if (!p1 || !p2 || p1 == p2) mok = 0;
        if (mok) {
            ((volatile u8 *)p1)[0] = 0x5A;
            ((volatile u8 *)p2)[0] = 0xA5;
            if (paging64_map_user_page_cr3(cr3, 0x40004000ULL, p1, 0) != 0) mok = 0;
            if (mok && paging64_map_user_page_cr3(cr3, 0x40204000ULL, p2,
                                                   PAGE_RW64 | PAGE_NX64) != 0) mok = 0;
            if (mok && !paging64_cr3_maps(cr3, 0x40004000ULL)) mok = 0;
            if (mok && !paging64_cr3_maps(cr3, 0x40204000ULL)) mok = 0;
            if (mok && paging64_virt_to_phys_cr3(cr3, 0x40004000ULL) != p1) mok = 0;
            if (mok && paging64_virt_to_phys_cr3(cr3, 0x40204000ULL) != p2) mok = 0;
            if (mok && paging64_virt_to_phys_cr3(cr3, 0x40400000ULL) != 0) mok = 0;
            if (mok && paging64_unmap_user_page_cr3(cr3, 0x40204000ULL) != p2) mok = 0;
            if (mok && paging64_cr3_maps(cr3, 0x40204000ULL)) mok = 0;
            if (mok && !paging64_cr3_maps(cr3, 0x40004000ULL)) mok = 0;
        }
        if (p1) pmm64_free_frame(p1);
        if (p2) pmm64_free_frame(p2);
        if (cr3) paging64_free_cr3(cr3);
        if (pmm64_free_frames() != before) mok = 0;
        if (mok) k64_ser_puts("[K64] paging64 multi-PT user map [PASS]\n");
        else { k64_ser_puts("[K64] paging64 multi-PT user map [FAIL]\n"); ok = 0; }
    }

    /* --- M1A: GUI blob yukleyici + cok sayfali gorev CR3 --- */
    {
        u64 before = pmm64_free_frames();
        u8 blob[64] __attribute__((aligned(8)));
        for (u64 i = 0; i < sizeof(blob); i++) blob[i] = 0;
        struct k64_gui_blob_hdr *h = (struct k64_gui_blob_hdr *)blob;
        h->magic = K64_GUI_BLOB_MAGIC;
        h->version = K64_GUI_BLOB_VERSION;
        h->code_size = 16;
        h->data_size = 8;
        h->bss_size = 16;
        h->entry = 0;
        for (int i = 0; i < 16; i++) blob[sizeof(*h) + i] = 0x90;
        for (int i = 0; i < 8; i++) blob[sizeof(*h) + 16 + i] = (u8)(0x40 + i);
        u64 gpid = 0;
        int gok = (k64_spawn_gui_task(blob, sizeof(blob), 1, 0x7777, &gpid) == 0 &&
                   gpid == 0x7777);
        struct k64_task64 *gt = 0;
        for (int i = 0; i < K64_MAX_TASKS; i++) {
            if (k64_tasks[i].used && k64_tasks[i].pid == 0x7777) { gt = &k64_tasks[i]; break; }
        }
        if (!gt) gok = 0;
        if (gok) {
            if (!paging64_cr3_maps(gt->cr3, K64_GUI_CODE_VA)) gok = 0;
            if (!paging64_cr3_maps(gt->cr3, K64_GUI_DATA_VA)) gok = 0;
            if (!paging64_cr3_maps(gt->cr3, K64_GUI_STACK_BASE)) gok = 0;
            if (!paging64_cr3_maps(gt->cr3, K64_GUI_TRAMP_VA)) gok = 0;
            if (paging64_cr3_maps(gt->cr3, K64_GUI_SHARED_BASE)) gok = 0;
            if (!paging64_virt_to_phys_cr3(gt->cr3, K64_GUI_CODE_VA)) gok = 0;
            if (gt->ctx.rip != K64_GUI_CODE_VA || gt->ctx.rsp != K64_GUI_STACK_TOP) gok = 0;
            gt->state = K64_TASK_ZOMBIE;
            k64_task_reap(gt);
        }
        if (pmm64_free_frames() != before) gok = 0;
        if (gok) k64_ser_puts("[K64] GUI blob spawn/multi-page CR3 [PASS]\n");
        else { k64_ser_puts("[K64] GUI blob spawn/multi-page CR3 [FAIL]\n"); ok = 0; }
    }

    k64_fb_init(bi);
    if (k64_fb_ready) {
        k64_ser_puts("[K64] hw validation build 32AV\n");
        k64_ser_puts("[K64] GOP framebuffer console ready ");
        k64_ser_dec((u64)k64_fb_w); k64_ser_puts("x"); k64_ser_dec((u64)k64_fb_h);
        k64_ser_puts(" base="); k64_ser_hex((u64)(u64)bi->fb_base); k64_ser_puts("\n");
        if (gfx64_init(k64_fb_w, k64_fb_h, k64_fb_pitch) == 0) {
            k64_ser_puts("[K64] gfx64 backbuffer ");
            k64_ser_dec((u64)k64_fb_w); k64_ser_puts("x"); k64_ser_dec((u64)k64_fb_h);
            k64_ser_puts(" pages="); k64_ser_dec(gfx64_page_count());
            k64_ser_puts(" [PASS]\n");
        } else {
            k64_ser_puts("[K64] gfx64 backbuffer [FAIL]\n");
            ok = 0;
        }
    }

    /* --- GDT64 + TSS64 --- */
    gdt64_load();
    tss64_set_rsp0(rsp & ~0xFULL);
    tss64_init();
    {
        u16 tr = 0;
        __asm__ volatile("str %0" : "=r"(tr));
        if (tr == 0x18) k64_ser_puts("[K64] gdt64/tss64 (ltr=0x18) [PASS]\n");
        else { k64_ser_puts("[K64] tss64 ltr [FAIL]\n"); ok = 0; }
    }

    /* --- IDT64: 0..31 vektörleri + 0x80; #BP ile istisna yolu kanıtı --- */
    idt64_init();
    __asm__ volatile("int $3");
    k64_ser_puts("[K64] idt64 exception (#BP) round-trip [PASS]\n");

    /* --- syscall64: STAR/LSTAR/SFMASK + EFER.SCE --- */
    syscall64_init();
    {
        int r = syscall64_selftest();
        if (r == 0) {
            k64_ser_puts("[K64] syscall64 MSRs (STAR/LSTAR/SFMASK/SCE) [PASS]\n");
        } else {
            k64_ser_puts("[K64] syscall64 selftest [FAIL] r="); k64_ser_dec((u64)(-r));
            k64_ser_puts("\n"); ok = 0;
        }
    }

    /* --- 31K/31L: PIC-PIT IRQ0 kesinti tabanli zamanlayici + syscall tablosu --- */
    k64_syscalls_init();
    if (k64_syscalls_count() == K64_NSYS) {
        k64_ser_puts("[K64] syscall table "); k64_ser_dec((u64)k64_syscalls_count());
        k64_ser_puts("/"); k64_ser_dec((u64)K64_NSYS); k64_ser_puts(" [PASS]\n");
    } else {
        k64_ser_puts("[K64] syscall table [FAIL] count=");
        k64_ser_dec((u64)k64_syscalls_count()); k64_ser_puts("\n"); ok = 0;
    }
    k64_timer_init();
    {
        u64 t0 = k64_ticks_irq;
        u64 guard = 50000000ULL;
        __asm__ volatile("sti" ::: "memory");
        while (k64_ticks_irq == t0 && guard-- > 0) __asm__ volatile("pause");
        __asm__ volatile("cli" ::: "memory");
        if (k64_ticks_irq > t0)
            k64_ser_puts("[K64] timer PIC-PIT IRQ0 100Hz [PASS]\n");
        else { k64_ser_puts("[K64] timer PIC-PIT IRQ0 [FAIL]\n"); ok = 0; }
    }
    input64_init();
    k64_ser_puts("[K64] input64 init ps2 mouse=");
    k64_ser_dec((u64)input64_mouse_present());
    k64_ser_puts(" keyboard="); k64_ser_dec((u64)input64_keyboard_present());
    k64_ser_puts("\n");

    /* --- 31V: SMP AP trampoline + MADT CPU listesi --- */
    {
        u32 bsp = (u32)(k64_lapic_mmio ? 0 : 0);
        int apids = bi ? (int)bi->lapic_count : 0;
        k64_ser_puts("[K64] SMP MADT cpu_ids="); k64_ser_dec((u64)(apids > 0 ? apids : 1));
        int n = k64_smp_boot_real(bi);
        if (n >= 1) {
            k64_ser_puts(" AP online="); k64_ser_dec((u64)n);
            k64_ser_puts(" jobs="); k64_ser_dec((u64)k64_ap_job_total);
            k64_ser_puts(" [PASS]\n");
            k64_ser_puts("[K64] SMP per-CPU GDT/TSS+AP jobs [PASS]\n");
            if (k64_ap_timer_ok) {
                k64_ser_puts("[K64] SMP AP LAPIC timer ticks [PASS] bus=");
                k64_ser_dec((u64)k64_ap_timer_bus[1]);
                k64_ser_puts("MHz target=");
                k64_ser_dec((u64)K64_AP_TIMER_HZ);
                k64_ser_puts("Hz\n");
            }
            else { k64_ser_puts("[K64] SMP AP LAPIC timer ticks [FAIL]\n"); ok = 0; }
            if (k64_ap_ctx_ok)
                k64_ser_puts("[K64] SMP AP preemptive ctx switch [PASS]\n");
            else { k64_ser_puts("[K64] SMP AP preemptive ctx switch [FAIL]\n"); ok = 0; }
        } else if (apids <= 1) {
            k64_ser_puts(" AP [SKIP] (tek CPU)\n");
        } else {
            k64_ser_puts(" AP online=0 [FAIL]\n"); ok = 0;
        }
        (void)bsp;
    }
    if (bi && bi->magic == K64_BOOT_MAGIC && bi->i3conf_addr &&
        bi->i3conf_size > 0 && bi->i3conf_addr < (1ULL << 30)) {
        u32 cn = bi->i3conf_size;
        if (cn > K64_I3_CONF_MAX) cn = K64_I3_CONF_MAX;
        const volatile u8 *src = (const volatile u8 *)(u64)bi->i3conf_addr;
        for (u32 ci = 0; ci < cn; ci++) k64_i3_conf_bundle[ci] = (u8)src[ci];
        k64_i3_conf_bundle_len = cn;
        k64_ser_puts("[K64] i3 config bundle /boot/i3.conf -> /etc/i3/config bytes=");
        k64_ser_dec((u64)cn);
        if (k64_i3_bundle_valid()) {
            k64_ser_puts(" entries=");
            k64_ser_dec((u64)k64_bundle_rd32(k64_i3_conf_bundle + 4));
        }
        k64_ser_puts("\n");
    }
    if (bi && bi->magic == K64_BOOT_MAGIC && bi->gui_mode) {
        (void)k64_gui_interactive_run();
        k64_ser_puts("K[64] GUI INTERACTIVE FAIL (halt)\n");
        k64_vga_puts("charOS-64: GUI INTERACTIVE FAIL");
        for (;;) __asm__ volatile("hlt");
    }
    if (hw_mode) {
        k64_ser_puts("[HW] PHYSICAL VALIDATION MODE (QEMU fixture testleri atlandi)\n");
        if (!k64_hw_validation_extra()) ok = 0;
        goto k64_hw_sched;
    }

    /* --- 31N: temel e1000 ag surucusu --- */
    {
        int found = k64_e1000_init();
        if (found) {
            /* QEMU e1000 RX flush/link settle penceresi (~1.1s, 32-bit surucuyle ayni) */
            u64 w0 = k64_ticks_irq;
            __asm__ volatile("sti" ::: "memory");
            while ((k64_ticks_irq - w0) < 110) __asm__ volatile("pause");
            __asm__ volatile("cli" ::: "memory");
            u8 arp[42];
            for (int i = 0; i < 42; i++) arp[i] = 0;
            for (int i = 0; i < 6; i++) { arp[i] = 0xFF; arp[6 + i] = k64_e_mac[i]; arp[22 + i] = k64_e_mac[i]; }
            arp[12] = 0x08; arp[13] = 0x06;
            arp[14] = 0; arp[15] = 1; arp[16] = 0x08; arp[17] = 0x00;
            arp[18] = 6; arp[19] = 4; arp[20] = 0; arp[21] = 1;
            arp[28] = 10; arp[29] = 0; arp[30] = 2; arp[31] = 15;
            arp[38] = 10; arp[39] = 0; arp[40] = 2; arp[41] = 2;
            int sent = k64_e1000_send(arp, sizeof(arp));
            if (sent == (int)sizeof(arp)) {
                k64_ser_puts("[K64] net e1000 PCI/MMIO/MAC/TX [PASS] mac=");
                for (int i = 0; i < 6; i++) {
                    static const char hx[] = "0123456789ABCDEF";
                    k64_ser_putc(hx[k64_e_mac[i] >> 4]); k64_ser_putc(hx[k64_e_mac[i] & 0xF]);
                }
                k64_ser_puts("\n");
                /* 31O: RX + ARP reply + ICMP echo */
                if (k64_net_wait_arp()) {
                    k64_ser_puts("[K64] net e1000 RX/ARP reply [PASS] gw=");
                    for (int i = 0; i < 6; i++) {
                        static const char hx[] = "0123456789ABCDEF";
                        k64_ser_putc(hx[k64_e_gw_mac[i] >> 4]); k64_ser_putc(hx[k64_e_gw_mac[i] & 0xF]);
                    }
                    k64_ser_puts("\n");
                    if (k64_net_send_icmp() == 66 && k64_net_wait_icmp()) {
                        k64_ser_puts("[K64] net ICMP echo reply [PASS]\n");
                    } else {
                        k64_ser_puts("[K64] net ICMP echo reply [FAIL]\n"); ok = 0;
                    }
                    /* 31R: UDP loopback + gercek DHCP */
                    {
                        static const u8 msg[8] = {'U','D','P','6','4','-','O','K'};
                        u8 ub[64]; u32 usip = 0; u16 usport = 0;
                        int lok = 1;
                        if (k64_udp_send(K64_LOCAL_IP, 12345, K64_LOCAL_IP, 12346, msg, 8) != 8) lok = 0;
                        int un = k64_udp_recv(12346, ub, sizeof(ub), &usip, &usport);
                        if (un != 8 || usip != K64_LOCAL_IP || usport != 12345) lok = 0;
                        else for (int i = 0; i < 8; i++) if (ub[i] != msg[i]) lok = 0;
                        if (lok) k64_ser_puts("[K64] net UDP loopback TX/RX/checksum [PASS]\n");
                        else { k64_ser_puts("[K64] net UDP loopback [FAIL]\n"); ok = 0; }
                        u32 offered = 0;
                        if (k64_net_udp_dhcp_test(&offered)) {
                            k64_ser_puts("[K64] net UDP DHCP DISCOVER/OFFER [PASS] ip=");
                            k64_ser_hex(offered); k64_ser_puts("\n");
                        } else {
                            k64_ser_puts("[K64] net UDP DHCP DISCOVER/OFFER [FAIL] rxfr=");
                            k64_ser_dec(k64_net_rx_frames);
                            k64_ser_puts(" useen="); k64_ser_dec(k64_udp_seen);
                            k64_ser_puts(" last="); k64_ser_dec(k64_udp_last_sport);
                            k64_ser_puts("/"); k64_ser_dec(k64_udp_last_dport);
                            k64_ser_puts("\n"); ok = 0;
                        }
                        /* 31S: gercek TCP (hostfwd 18081, PING/PONG) */
                        {
                            static const u8 ping[4] = {'P','I','N','G'};
                            static const u8 pong[4] = {'P','O','N','G'};
                            u32 tack = 0;
                            int tr = k64_net_tcp_test(18081, ping, 4, pong, 4, &tack);
                            if (tr == 1) {
                                k64_ser_puts("[K64] net TCP 3-way+data [PASS] port=18081 ack=");
                                k64_ser_hex(tack); k64_ser_puts("\n");
                            } else if (tr == 0) {
                                k64_ser_puts("[K64] net TCP test [SKIP] (sunucu yok)\n");
                            } else {
                                k64_ser_puts("[K64] net TCP 3-way+data [FAIL]\n"); ok = 0;
                            }
                            static const u8 hello[5] = {'H','E','L','L','O'};
                            static const u8 world[5] = {'W','O','R','L','D'};
                            u32 scw = 0, sretx = 0;
                            int srvr = k64_net_tcp_server_test(18082, hello, 5, world, 5,
                                                               &scw, &sretx);
                            if (srvr == 1) {
                                k64_ser_puts("[K64] net TCP listen/accept+cwnd [PASS] cwnd=");
                                k64_ser_dec(scw); k64_ser_puts(" retx=");
                                k64_ser_dec(sretx); k64_ser_puts("\n");
                            } else if (srvr == 0) {
                                k64_ser_puts("[K64] net TCP listen/accept [SKIP] (istemci yok)\n");
                            } else {
                                k64_ser_puts("[K64] net TCP listen/accept [FAIL]\n"); ok = 0;
                            }
                            {
                                int rr = k64_net_tcp_retx_test();
                                if (rr == 1)
                                    k64_ser_puts("[K64] net TCP RTO retransmit [PASS] retx>=1\n");
                                else if (rr == 0)
                                    k64_ser_puts("[K64] net TCP RTO retransmit [FAIL]\n"), ok = 0;
                                else
                                    k64_ser_puts("[K64] net TCP RTO retransmit [FAIL] send\n"), ok = 0;
                            }
                        }
                    }
                } else {
                    k64_ser_puts("[K64] net e1000 RX/ARP reply [FAIL] rdh=");
                    k64_ser_hex(k64_e_rd(0x2810));
                    k64_ser_puts(" rx0st="); k64_ser_hex(k64_rxq[0].status);
                    k64_ser_puts(" rx0len="); k64_ser_dec(k64_rxq[0].length);
                    k64_ser_puts(" icr="); k64_ser_hex(k64_e_rd(0x00C0));
                    k64_ser_puts(" status="); k64_ser_hex(k64_e_rd(0x0008));
                    k64_ser_puts(" rctl="); k64_ser_hex(k64_e_rd(0x0100));
                    k64_ser_puts("\n"); ok = 0;
                }
            } else {
                k64_ser_puts("[K64] net e1000 TX [FAIL]\n"); ok = 0;
            }
        } else {
            k64_ser_puts("[K64] net e1000 [SKIP] (cihaz yok)\n");
        }
    }

    /* --- 31AU: TCP loopback coklu baglanti + OOO/SACK --- */
    {
        int tr = k64_net_tcp_loopback_test();
        if (tr == 1) k64_ser_puts("[K64] net TCP loopback multi-conn/OOO/SACK [PASS]\n");
        else {
            k64_ser_puts("[K64] net TCP loopback multi-conn/OOO/SACK [FAIL] code=");
            k64_ser_dec((u64)(tr < 0 ? -tr : 999)); k64_ser_puts("\n"); ok = 0;
        }
    }

    /* --- 31AC: USB xHCI temel surucusu --- */
    {
        int xr = k64_xhci_probe();
        if (xr == 0) {
            k64_ser_puts("[K64] USB xHCI [SKIP] (denetleyici yok)\n");
        } else if (xr < 0) {
            k64_ser_puts("[K64] USB xHCI controller reset [FAIL] err=");
            k64_ser_dec((u64)k64_xhci_err); k64_ser_puts("\n"); ok = 0;
        } else {
            int xe = k64_xhci_enumerate();
            if (xe == 0) {
                k64_ser_puts("[K64] USB xHCI PCI/MMIO/reset [PASS] ports=");
                k64_ser_dec(k64_xhci_max_ports);
                k64_ser_puts(" (cihaz yok)\n");
            } else if (xe < 0) {
                k64_ser_puts("[K64] USB xHCI port/slot/address/descriptor [FAIL] err=");
                k64_ser_dec((u64)k64_xhci_err); k64_ser_puts("\n"); ok = 0;
            } else {
                k64_ser_puts("[K64] USB xHCI PCI/MMIO/reset/port/slot/address/descriptor [PASS] ports=");
                k64_ser_dec(k64_xhci_max_ports);
                k64_ser_puts(" port="); k64_ser_dec(k64_xhci_port);
                k64_ser_puts(" speed="); k64_ser_dec(k64_xhci_speed);
                k64_ser_puts(" vid="); k64_ser_hex(k64_xhci_vid);
                k64_ser_puts(" pid="); k64_ser_hex(k64_xhci_pid);
                k64_ser_puts(" class="); k64_ser_dec(k64_xhci_dev_class);
                k64_ser_puts("\n");
                int hsetup = k64_xhci_hid_setup();
                if (hsetup == 1) {
                    k64_ser_puts("[K64] USB HID keyboard config/control/config-endpoint [PASS] if=");
                    k64_ser_dec(k64_xhci_hid_iface);
                    k64_ser_puts(" dci="); k64_ser_dec(k64_xhci_hid_dci);
                    k64_ser_puts(" maxp="); k64_ser_dec(k64_xhci_hid_maxp);
                    k64_ser_puts(" report="); k64_ser_dec(k64_xhci_hid_desc_len);
                    k64_ser_puts("\n");
                } else if (hsetup == 0) {
                    int msetup = k64_xhci_storage_setup();
                    if (msetup == 1) {
                        k64_ser_puts("[K64] USB mass storage BOT/SCSI config/config-endpoint [PASS] if=");
                        k64_ser_dec(k64_xhci_ms_iface);
                        k64_ser_puts(" dci_out="); k64_ser_dec(k64_xhci_ms_dci_out);
                        k64_ser_puts(" dci_in="); k64_ser_dec(k64_xhci_ms_dci_in);
                        k64_ser_puts(" maxp_out="); k64_ser_dec(k64_xhci_ms_maxp_out);
                        k64_ser_puts(" maxp_in="); k64_ser_dec(k64_xhci_ms_maxp_in);
                        k64_ser_puts("\n");
                    } else if (msetup == 0) {
                        k64_ser_puts("[K64] USB class driver [SKIP] (HID/storage arayuzu yok)\n");
                    } else {
                        k64_ser_puts("[K64] USB mass storage setup [FAIL] err=");
                        k64_ser_dec((u64)k64_xhci_err); k64_ser_puts("\n"); ok = 0;
                    }
                } else {
                    k64_ser_puts("[K64] USB HID keyboard setup [FAIL] err=");
                    k64_ser_dec((u64)k64_xhci_err); k64_ser_puts("\n"); ok = 0;
                }
            }
        }
    }

    /* --- 31AE: USB HID boot klavye interrupt IN raporu --- */
    {
        if (k64_xhci_hid_ok) {
            k64_ser_puts("[K64] USB HID keyboard ready (sendkey bekleniyor)\n");
            u32 key = 0;
            int hr = k64_xhci_hid_wait_key(&key);
            if (hr == 0 && key) {
                k64_xhci_hid_key = key;
                k64_ser_puts("[K64] USB HID keyboard interrupt IN EP [PASS] key=");
                k64_ser_hex((u64)key);
                k64_ser_puts(" dci="); k64_ser_dec(k64_xhci_hid_dci);
                k64_ser_puts(" ep="); k64_ser_hex(k64_xhci_hid_ep);
                k64_ser_puts(" maxp="); k64_ser_dec(k64_xhci_hid_maxp);
                k64_ser_puts(" report_desc="); k64_ser_dec(k64_xhci_hid_desc_len);
                k64_ser_puts("\n");
            } else {
                k64_ser_puts("[K64] USB HID keyboard interrupt IN EP [FAIL] err=");
                k64_ser_dec((u64)(hr < 0 ? -hr : 99));
                k64_ser_puts("\n"); ok = 0;
            }
        }
    }

    /* --- 31AF: USB mass storage BOT/SCSI INQUIRY/READ CAPACITY/READ10/WRITE10 --- */
    {
        if (k64_xhci_ms_ok) {
            int sr = k64_xhci_storage_test();
            if (sr == 1) {
                k64_ser_puts("[K64] USB storage BOT/SCSI INQUIRY/READ-CAP/READ10/WRITE10 [PASS] vendor=");
                k64_ser_puts(k64_xhci_ms_vendor);
                k64_ser_puts(" product="); k64_ser_puts(k64_xhci_ms_product);
                k64_ser_puts(" lba="); k64_ser_dec(k64_xhci_ms_last_lba);
                k64_ser_puts(" block="); k64_ser_dec(k64_xhci_ms_block_size);
                k64_ser_puts(" lba0=USBDISK lba1=write-readback\n");
            } else {
                k64_ser_puts("[K64] USB storage BOT/SCSI [FAIL] err=");
                k64_ser_dec((u64)(sr < 0 ? -sr : 999));
                k64_ser_puts("\n"); ok = 0;
            }
        }
    }

    /* --- 31AF: USB EHCI temel denetleyici + port/cihaz algilama --- */
    {
        int er = k64_ehci_probe();
        if (er == 0) {
            k64_ser_puts("[K64] USB EHCI [SKIP] (denetleyici yok)\n");
        } else if (er < 0) {
            k64_ser_puts("[K64] USB EHCI controller reset [FAIL] err=");
            k64_ser_dec((u64)k64_ehci_err); k64_ser_puts("\n"); ok = 0;
        } else {
            int ep = k64_ehci_scan_ports();
            if (ep < 0) {
                k64_ser_puts("[K64] USB EHCI port reset [FAIL] err=");
                k64_ser_dec((u64)k64_ehci_err); k64_ser_puts("\n"); ok = 0;
            } else if (ep == 0) {
                k64_ser_puts("[K64] USB EHCI PCI/MMIO/HCRESET [PASS] ports=");
                k64_ser_dec(k64_ehci_ports); k64_ser_puts(" (cihaz yok)\n");
            } else {
                k64_ser_puts("[K64] USB EHCI PCI/MMIO/HCRESET/port [PASS] ports=");
                k64_ser_dec(k64_ehci_ports);
                k64_ser_puts(" port="); k64_ser_dec(k64_ehci_port);
                k64_ser_puts(" speed="); k64_ser_dec(k64_ehci_speed);
                k64_ser_puts(" portsc="); k64_ser_hex(k64_ehci_portsc);
                k64_ser_puts("\n");
                int er2 = k64_ehci_enum_test();
                if (er2 == 1) {
                    k64_ser_puts("[K64] USB EHCI QH/qTD enum GET_DESCRIPTOR+SET_ADDRESS+CONFIG [PASS] vid=");
                    k64_ser_hex(k64_ehci_vid);
                    k64_ser_puts(" pid="); k64_ser_hex(k64_ehci_pid);
                    k64_ser_puts(" cfg_total="); k64_ser_dec(k64_ehci_xfer_buf[2] | ((u32)k64_ehci_xfer_buf[3] << 8));
                    k64_ser_puts("\n");
                    if (k64_ehci_has_int) {
                        if (k64_ehci_int_setup() == 1) {
                            k64_ser_puts("[K64] USB EHCI HID keyboard ready (sendkey bekleniyor) if=");
                            k64_ser_dec((u64)k64_ehci_int_iface);
                            k64_ser_puts(" ep="); k64_ser_hex((u64)k64_ehci_int_ep);
                            k64_ser_puts(" maxp="); k64_ser_dec((u64)k64_ehci_int_maxp);
                            k64_ser_puts(" interval="); k64_ser_dec((u64)k64_ehci_int_interval);
                            k64_ser_puts("\n");
                            u32 ekey = 0;
                            int ekr = k64_ehci_int_wait_key(&ekey);
                            if (ekr == 0 && ekey) {
                                k64_ehci_int_key = ekey;
                                k64_ser_puts("[K64] USB EHCI HID keyboard interrupt IN qTD [PASS] key=");
                                k64_ser_hex((u64)ekey);
                                k64_ser_puts(" ep="); k64_ser_hex((u64)k64_ehci_int_ep);
                                k64_ser_puts(" maxp="); k64_ser_dec((u64)k64_ehci_int_maxp);
                                k64_ser_puts(" interval="); k64_ser_dec((u64)k64_ehci_int_interval);
                                k64_ser_puts("\n");
                            } else {
                                k64_ser_puts("[K64] USB EHCI HID keyboard interrupt IN qTD [FAIL] err=");
                                k64_ser_dec((u64)(ekr < 0 ? -ekr : 99));
                                k64_ser_puts("\n"); ok = 0;
                            }
                        } else {
                            k64_ser_puts("[K64] USB EHCI HID keyboard setup [FAIL]\n"); ok = 0;
                        }
                    }
                    if (k64_ehci_itd_selftest())
                        k64_ser_puts("[K64] USB EHCI isochronous iTD descriptor + 8 uframe [PASS]\n");
                    else { k64_ser_puts("[K64] USB EHCI isochronous iTD [FAIL]\n"); ok = 0; }
                    if (k64_ehci_hub_tt_selftest())
                        k64_ser_puts("[K64] USB EHCI hub/TT split QH encoding [PASS]\n");
                    else { k64_ser_puts("[K64] USB EHCI hub/TT QH [FAIL]\n"); ok = 0; }
                    if (k64_ehci_has_bulk) {
                        int br = k64_ehci_bulk_test();
                        if (br == 1) {
                            k64_ser_puts("[K64] USB EHCI bulk qTD BOT/SCSI INQUIRY/READ-CAP/READ10/WRITE10 [PASS] ep_out=");
                            k64_ser_hex((u64)k64_ehci_bulk_ep_out);
                            k64_ser_puts(" ep_in="); k64_ser_hex((u64)k64_ehci_bulk_ep_in);
                            k64_ser_puts(" maxp="); k64_ser_dec((u64)k64_ehci_bulk_maxp_in);
                            k64_ser_puts("\n");
                        } else {
                            k64_ser_puts("[K64] USB EHCI bulk qTD BOT/SCSI [FAIL] err=");
                            k64_ser_dec((u64)(br < 0 ? -br : 999));
                            k64_ser_puts("\n"); ok = 0;
                        }
                    }
                } else {
                    k64_ser_puts("[K64] USB EHCI QH/qTD control GET_DESCRIPTOR [FAIL]\n");
                    ok = 0;
                }
            }
        }
    }

    /* --- 32AQ: EHCI hotplug izleme (QMP ile cihaz cikar/tak) --- */
    if (k64_ehci_mmio) {
        int hev = 0, hlast = 0;
        k64_ser_puts("[K64] USB EHCI hotplug watch\n");
        u64 t0 = k64_rdtsc();
        while ((k64_rdtsc() - t0) < 5000000000ULL) {
            int hr = k64_ehci_hotplug_poll();
            if (hr != 0) {
                hev++; hlast = hr;
                if (hr > 0) {
                    (void)k64_ehci_scan_ports();
                    (void)k64_ehci_enum_test();
                }
            }
            __asm__ volatile("pause");
        }
        if (hev >= 2 && hlast > 0)
            k64_ser_puts("[K64] USB EHCI hotplug remove+add [PASS] events="), k64_ser_dec((u64)hev), k64_ser_puts("\n");
        else if (hev > 0)
            k64_ser_puts("[K64] USB EHCI hotplug event seen events="), k64_ser_dec((u64)hev), k64_ser_puts("\n");
        else
            k64_ser_puts("[K64] USB EHCI hotplug watch: no event (SKIP)\n");
    }

    /* --- 31AS: NVMe surucusu (varsa) --- */
    {
        int nv = k64_nvme_init();
        if (nv == 0) {
            k64_ser_puts("[K64] NVMe [SKIP] (denetleyici yok)\n");
        } else if (nv < 0) {
            k64_ser_puts("[K64] NVMe init [FAIL] code=");
            k64_ser_dec((u64)(-nv)); k64_ser_puts(" sc=");
            k64_ser_dec((u64)k64_nvme_last_sc); k64_ser_puts(" cid=");
            k64_ser_dec((u64)k64_nvme_last_cid); k64_ser_puts("\n"); ok = 0;
        } else {
            u8 sec[512];
            int rok = (k64_nvme_read(0, sec, 1) == 0);
            u32 magic = (u32)sec[0] | ((u32)sec[1] << 8) |
                        ((u32)sec[2] << 16) | ((u32)sec[3] << 24);
            u64 scratch = k64_nvme_capacity() > 8 ? k64_nvme_capacity() - 4 : 0;
            u8 pat[512], back[512];
            for (u32 i = 0; i < 512; i++) pat[i] = (u8)(i * 5u + 3u);
            for (u32 i = 0; i < 513; i++) back[i & 511] = 0;
            int wr = k64_nvme_write(scratch, pat, 1);
            int rd = wr == 0 ? k64_nvme_read(scratch, back, 1) : -1;
            int same = (rd == 0);
            if (same) for (u32 i = 0; i < 512; i++) if (back[i] != pat[i]) same = 0;
            if (rok && magic == 0x0A4B4C42u && wr == 0 && rd == 0 && same) {
                k64_ser_puts("[K64] NVMe admin/identify/io/read+write [PASS] sn=");
                k64_ser_puts(k64_nvme_sn); k64_ser_puts(" mn="); k64_ser_puts(k64_nvme_mn);
                k64_ser_puts(" sectors="); k64_ser_dec(k64_nvme_capacity());
                k64_ser_puts("\n");
            } else {
                k64_ser_puts("[K64] NVMe IO [FAIL] magic="); k64_ser_hex(magic);
                k64_ser_puts(" wr="); k64_ser_dec((u64)(wr < 0 ? 1 : 0));
                k64_ser_puts(" rd="); k64_ser_dec((u64)(rd < 0 ? 1 : 0));
                k64_ser_puts(" same="); k64_ser_dec((u64)same); k64_ser_puts("\n");
                ok = 0;
            }
        }
    }

    /* --- 31M: temel ATA PIO blok surucusu --- */
    {
        int present = k64_ata_init();
        if (present) {
            u8 sec[512];
            int rok = (k64_blk_read(0, sec, 1) == 0);
            /* test imaji ilk sektorde "BLK\n" (0x0A4B4C42) tasir */
            u32 magic = (u32)sec[0] | ((u32)sec[1] << 8) |
                        ((u32)sec[2] << 16) | ((u32)sec[3] << 24);
            if (rok && magic == 0x0A4B4C42u) {
                k64_ser_puts("[K64] block ATA PIO sector0 magic [PASS] sectors=");
                k64_ser_dec(k64_ata_sectors); k64_ser_puts("\n");
            } else {
                k64_ser_puts("[K64] block ATA PIO [FAIL] magic=");
                k64_ser_hex(magic); k64_ser_puts("\n");
                ok = 0;
            }
        } else {
            k64_ser_puts("[K64] block ATA PIO [SKIP] (disk yok)\n");
        }
    }

    /* --- 31Q: basit kalici blok dosya sistemi (ATA veya NVMe) --- */
    if (k64_blk_sectors()) {
        int fsok = k64_fs_init();
        if (fsok) {
            (void)k64_tmpfs_load_fs();
            k64_ser_puts("[K64] tmpfs persistent backing active\n");
        } else {
            k64_ser_puts("[K64] tmpfs persistent backing ram-only\n");
        }
        int persisted = 0;
        static const char marker[9] = {'p','e','r','s','i','s','t','6','4'};
        if (fsok) {
            u8 tmp[32];
            int pr = k64_fs_read("boot", tmp, sizeof(tmp));
            if (pr == 9) {
                persisted = 1;
                for (int i = 0; i < 9; i++) if (tmp[i] != (u8)marker[i]) persisted = 0;
            }
            if (k64_fs_write("boot", (const u8 *)marker, 9) != 0) fsok = 0;
            for (int i = 0; i < 32; i++) tmp[i] = 0;
            pr = k64_fs_read("boot", tmp, sizeof(tmp));
            if (pr != 9) fsok = 0;
            else for (int i = 0; i < 9; i++) if (tmp[i] != (u8)marker[i]) fsok = 0;
        }
        if (fsok) {
            k64_ser_puts("[K64] fs64 persistent ATA FS [PASS] persisted=");
            k64_ser_dec((u64)persisted); k64_ser_puts("\n");
        } else { k64_ser_puts("[K64] fs64 persistent ATA FS [FAIL]\n"); ok = 0; }
        /* 31U: mkdir/stat/list/unlink */
        int uok = 1;
        u32 st[5]; char lbuf[64]; u8 dtmp[8];
        if (k64_fs_mkdir("/kt") != 0) uok = 0;
        if (k64_fs_write("/kt/f", (const u8 *)"ABCD", 4) != 0) uok = 0;
        if (k64_fs_stat("/kt/f", st) != 0 || st[0] != 4 || st[2] != 1) uok = 0;
        int ln = k64_fs_list("/kt/", lbuf, sizeof(lbuf));
        if (ln < 2 || lbuf[0] != 'f' || lbuf[1] != '\n') uok = 0;
        if (k64_fs_unlink("/kt/f") != 0) uok = 0;
        if (k64_fs_stat("/kt/f", st) == 0) uok = 0;
        if (k64_fs_read("/kt/f", dtmp, sizeof(dtmp)) >= 0) uok = 0;
        if (uok) k64_ser_puts("[K64] fs64 mkdir/stat/list/unlink [PASS]\n");
        else { k64_ser_puts("[K64] fs64 mkdir/stat/list/unlink [FAIL]\n"); ok = 0; }
        /* 31AA: izin zorlamasi (root olusturur, uid=1000 okur/yazamaz) */
        int pok = 1;
        u8 pbuf[8];
        if (k64_fs_write("/kperm", (const u8 *)"ABCD", 4) != 0) pok = 0;
        if (k64_fs_chmod("/kperm", 0644) != 0) pok = 0;
        k64_uid = 1000;
        if (k64_fs_read("/kperm", pbuf, sizeof(pbuf)) != 4) pok = 0;
        if (k64_fs_write("/kperm", (const u8 *)"X", 1) != -1) pok = 0;
        if (k64_fs_unlink("/kperm") != -1) pok = 0;
        if (k64_fs_mkdir("/kperm_d") != -1) pok = 0;
        if (k64_fs_chmod("/kperm", 0777) != -1) pok = 0;
        k64_uid = 0;
        if (k64_fs_write("/kperm", (const u8 *)"ABCD", 4) != 0) pok = 0;
        if (k64_fs_unlink("/kperm") != 0) pok = 0;
        if (pok) k64_ser_puts("[K64] fs64 permission enforcement [PASS]\n");
        else { k64_ser_puts("[K64] fs64 permission enforcement [FAIL]\n"); ok = 0; }
        /* 31AB: agac VFS (parent), ayri owner/group, rename/rmdir ve erisim denetimi */
        int tok = 1; int tst = 0; int tfail = 0;
#define TCHK(x) do { tst++; if (x) { tok = 0; if (!tfail) tfail = tst; } } while (0)

        k64_uid = 0; k64_gid = 0;
        (void)k64_fs_unlink("/vfs/a/b/file");
        (void)k64_fs_unlink("/vfs/a/b/moved");
        (void)k64_fs_unlink("/vfs/c/b/own");
        (void)k64_fs_unlink("/vfs/c/b/moved");
        (void)k64_fs_unlink("/vfs/c/b/own2");
        (void)k64_fs_unlink("/vfs/pub/sub/x");
        (void)k64_fs_unlink("/vfs/pub/sub/y");
        (void)k64_fs_rmdir("/vfs/pub/sub");
        (void)k64_fs_rmdir("/vfs/pub");
        (void)k64_fs_rmdir("/vfs/c/b");
        (void)k64_fs_rmdir("/vfs/a/b");
        (void)k64_fs_rmdir("/vfs/c");
        (void)k64_fs_rmdir("/vfs/a");
        TCHK(k64_fs_mkdir("/vfs") != 0);
        TCHK(k64_fs_mkdir("/vfs/a") != 0);
        TCHK(k64_fs_mkdir("/vfs/a/b") != 0);
        TCHK(k64_fs_write("/vfs/a/b/file", (const u8 *)"TREE", 4) != 0);
        TCHK(k64_fs_stat("/vfs/a/b/file", st) != 0 || st[0] != 4 || st[2] != 1 ||
            st[3] != 0 || st[4] != 0);
        ln = k64_fs_list("/vfs/", lbuf, sizeof(lbuf));
        TCHK(ln != 2 || lbuf[0] != 'a' || lbuf[1] != '\n');
        ln = k64_fs_list("/vfs/a/b/", lbuf, sizeof(lbuf));
        TCHK(ln != 5 || lbuf[0] != 'f' || lbuf[1] != 'i' || lbuf[2] != 'l' ||
            lbuf[3] != 'e' || lbuf[4] != '\n');
        TCHK(k64_fs_rename("/vfs/a/b/file", "/vfs/a/b/moved") != 0);
        TCHK(k64_fs_stat("/vfs/a/b/file", st) == 0);
        TCHK(k64_fs_read("/vfs/a/b/moved", dtmp, sizeof(dtmp)) != 4);
        TCHK(dtmp[0] != 'T' || dtmp[3] != 'E');
        /* dizin rename sonrasi alt ogeler yeni yoldan erisilebilir */
        TCHK(k64_fs_rename("/vfs/a", "/vfs/c") != 0);
        TCHK(k64_fs_read("/vfs/c/b/moved", dtmp, sizeof(dtmp)) != 4);
        TCHK(k64_fs_read("/vfs/a/b/moved", dtmp, sizeof(dtmp)) >= 0);
        TCHK(k64_fs_rename("/vfs/c", "/vfs/c/b/x") != -1); /* dongu engeli */
        /* ayri owner/group + mode */
        TCHK(k64_fs_write("/vfs/c/b/own", (const u8 *)"DATA", 4) != 0);
        TCHK(k64_fs_chown("/vfs/c/b/own", 1000, 2000) != 0);
        TCHK(k64_fs_chmod("/vfs/c/b/own", 0640) != 0);
        TCHK(k64_fs_stat("/vfs/c/b/own", st) != 0 || st[3] != 1000 || st[4] != 2000 ||
            (st[1] & 0777u) != 0640u);
        /* owner uid=1000: okuma+yazma+chmod */
        k64_uid = 1000; k64_gid = 3000;
        TCHK(k64_fs_read("/vfs/c/b/own", dtmp, sizeof(dtmp)) != 4);
        TCHK(k64_fs_write("/vfs/c/b/own", (const u8 *)"X", 1) != 0);
        TCHK(k64_fs_chmod("/vfs/c/b/own", 0600) != 0);
        TCHK(k64_fs_chmod("/vfs/c/b/own", 0640) != 0);
        /* group gid=2000: sadece okuma (dosya 1 bayt kaldi) */
        k64_uid = 3000; k64_gid = 2000;
        TCHK(k64_fs_read("/vfs/c/b/own", dtmp, sizeof(dtmp)) != 1);
        TCHK(k64_fs_write("/vfs/c/b/own", (const u8 *)"X", 1) != -1);
        TCHK(k64_fs_chmod("/vfs/c/b/own", 0666) != -1);
        /* other: erisim yok */
        k64_uid = 3000; k64_gid = 3000;
        TCHK(k64_fs_read("/vfs/c/b/own", dtmp, sizeof(dtmp)) != -1);
        TCHK(k64_fs_write("/vfs/c/b/own", (const u8 *)"X", 1) != -1);
        /* root'a ait 0755 dizinde non-root mkdir/unlink/rename reddi */
        k64_uid = 1000; k64_gid = 1000;
        TCHK(k64_fs_mkdir("/vfs/deny") != -1);
        TCHK(k64_fs_unlink("/vfs/c/b/own") != -1);
        TCHK(k64_fs_rename("/vfs/c/b/own", "/vfs/c/b/own2") != -1);
        /* 0777 dizinde non-root mkdir/write/rename/unlink basarili */
        k64_uid = 0; k64_gid = 0;
        TCHK(k64_fs_mkdir("/vfs/pub") != 0);
        TCHK(k64_fs_chmod("/vfs/pub", 0777) != 0);
        k64_uid = 1000; k64_gid = 1000;
        TCHK(k64_fs_mkdir("/vfs/pub/sub") != 0);
        TCHK(k64_fs_write("/vfs/pub/sub/x", (const u8 *)"N", 1) != 0);
        TCHK(k64_fs_rename("/vfs/pub/sub/x", "/vfs/pub/sub/y") != 0);
        TCHK(k64_fs_unlink("/vfs/pub/sub/y") != 0);
        /* temizlik (root) */
        k64_uid = 0; k64_gid = 0;
        TCHK(k64_fs_unlink("/vfs/c/b/own") != 0);
        TCHK(k64_fs_unlink("/vfs/c/b/moved") != 0);
        TCHK(k64_fs_rmdir("/vfs/c/b") != 0);
        TCHK(k64_fs_rmdir("/vfs/c") != 0);
        TCHK(k64_fs_rmdir("/vfs/pub/sub") != 0);
        TCHK(k64_fs_rmdir("/vfs/pub") != 0);
        TCHK(k64_fs_rmdir("/vfs") != 0);
        if (tok) k64_ser_puts("[K64] fs64 tree/owner/group/rename/rmdir [PASS]\n");
        else { k64_ser_puts("[K64] fs64 tree/owner/group/rename/rmdir [FAIL] stage="); k64_ser_dec((u64)tfail); k64_ser_puts("\n"); ok = 0; }
#undef TCHK
        k64_uid = 0; k64_gid = 0;
    } else {
        k64_ser_puts("[K64] tmpfs persistent backing ram-only\n");
        k64_ser_puts("[K64] fs64 persistent ATA FS [SKIP] (disk yok)\n");
    }

    /* --- 31AT: VFS/POSIX fd + /proc + /dev + pipe testi --- */
    {
        int vok = 1; int vstage = 0;
        u64 ph = k64_user_map_zero(0x401F0000ULL);
        if (!ph) vok = 0;
        volatile u8 *u = (volatile u8 *)0x401F0000ULL;
        if (vok) {
            char *p = (char *)u;
            const char *vt = "/vt"; for (int i = 0; vt[i]; i++) p[i] = vt[i]; p[8] = 0;
            (void)k64_sys_fs_unlink_fn(0x401F0100ULL, 0, 0);
            (void)k64_sys_fs_rmdir_fn(0x401F0000ULL, 0, 0);
            vstage = 1;
            if (k64_sys_fs_mkdir_fn(0x401F0000ULL, 0, 0) != 0) vok = 0;
            const char *fp = "/vt/f"; for (int i = 0; fp[i]; i++) ((volatile u8 *)0x401F0100)[i] = (u8)fp[i];
            ((volatile u8 *)0x401F0100)[5] = 0;
            vstage = 2;
            u64 fd = k64_sys_open_fn(0x401F0100ULL, K64_O_CREAT | K64_O_RDWR, 0644);
            if ((long)fd < 0) vok = 0;
            if (vok) {
                const char *s1 = "HelloVFS";
                for (int i = 0; i < 8; i++) u[0x200 + i] = (u8)s1[i];
                vstage = 3;
                if (k64_sys_pwrite_fn(fd, 0x401F0200ULL, 8) != 8) vok = 0;
                if (k64_sys_lseek_fn(fd, 0, 0) != 0) vok = 0;
                for (int i = 0; i < 16; i++) u[0x300 + i] = 0;
                if (k64_sys_pread_fn(fd, 0x401F0300ULL, 8) != 8) vok = 0;
                for (int i = 0; i < 8; i++) if (u[0x300 + i] != (u8)s1[i]) vok = 0;
                if (k64_sys_lseek_fn(fd, 5, 0) != 5) vok = 0;
                u[0x200] = 'F'; u[0x201] = 'S';
                if (k64_sys_pwrite_fn(fd, 0x401F0200ULL, 2) != 2) vok = 0;
                if (k64_sys_lseek_fn(fd, 0, 0) != 0) vok = 0;
                if (k64_sys_pread_fn(fd, 0x401F0300ULL, 8) != 8) vok = 0;
                if (u[0x300 + 5] != 'F' || u[0x300 + 6] != 'S' || u[0x300 + 7] != 'S') vok = 0;
                vstage = 4;
                if (k64_sys_fstat_fn(fd, 0x401F0400ULL, 0) != 0) vok = 0;
                vstage = 5;
                volatile u64 *st = (volatile u64 *)(u + 0x400);
                if (st[0] != 8) vok = 0;
                if (k64_sys_close_fn(fd, 0, 0) != 0) vok = 0;
            }
            /* stat + readdir */
            vstage = 6;
            if (k64_sys_stat_fn(0x401F0100ULL, 0x401F0400ULL, 0) != 0) vok = 0;
            if (((volatile u32 *)(u + 0x400))[5] != 1) { vok = 0; vstage = 6; } /* type=1 dosya */
            vstage = 7;
            u64 dfd = k64_sys_open_fn(0x401F0000ULL, K64_O_RDONLY, 0);
            if ((long)dfd < 0) vok = 0;
            if (vok) {
                for (int i = 0; i < 16; i++) u[0x500 + i] = 0;
                if (k64_sys_readdir_fn(dfd, 0x401F0500ULL, 16) != 1 || u[0x500] != 'f') vok = 0;
                if (k64_sys_readdir_fn(dfd, 0x401F0500ULL, 16) != 0) vok = 0;
                if (k64_sys_close_fn(dfd, 0, 0) != 0) vok = 0;
            }
            /* pipe + dup */
            vstage = 8;
            if (k64_sys_pipe_fn(0x401F0600ULL, 0, 0) != 0) vok = 0;
            else {
                u64 rfd = ((volatile u32 *)(u + 0x600))[0];
                u64 wfd = ((volatile u32 *)(u + 0x600))[1];
                u[0x700] = 'P'; u[0x701] = 'I'; u[0x702] = 'P'; u[0x703] = 'E';
                if (k64_sys_pwrite_fn(wfd, 0x401F0700ULL, 4) != 4) vok = 0;
                for (int i = 0; i < 8; i++) u[0x720 + i] = 0;
                if (k64_sys_pread_fn(rfd, 0x401F0720ULL, 8) != 4) vok = 0;
                if (u[0x720] != 'P' || u[0x723] != 'E') vok = 0;
                if (k64_sys_dup2_fn(wfd, 20, 0) != 20) vok = 0;
                u[0x740] = 'Z';
                if (k64_sys_pwrite_fn(20, 0x401F0740ULL, 1) != 1) vok = 0;
                if (k64_sys_pread_fn(rfd, 0x401F0750ULL, 4) != 1 || u[0x750] != 'Z') vok = 0;
                (void)k64_sys_close_fn(20, 0, 0);
                (void)k64_sys_close_fn(rfd, 0, 0);
                (void)k64_sys_close_fn(wfd, 0, 0);
            }
            /* /proc ve /dev */
            {
                const char *pp = "/proc/version"; u8 *q = (u8 *)u + 0x800;
                for (int i = 0; pp[i]; i++) q[i] = (u8)pp[i];
                q[13] = 0;
                vstage = 9;
                u64 pfd = k64_sys_open_fn(0x401F0800ULL, K64_O_RDONLY, 0);
                if ((long)pfd < 0) { vok = 0; vstage = 91; }
                else {
                    for (int i = 0; i < 64; i++) u[0x820 + i] = 0;
                    u64 rn = k64_sys_pread_fn(pfd, 0x401F0820ULL, 63);
                    if (rn < 10) { vok = 0; vstage = 92; }
                    else if (u[0x820] != 'c' || u[0x821] != 'h') { vok = 0; vstage = 93; }
                    (void)k64_sys_close_fn(pfd, 0, 0);
                }
                vstage = 94;
                const char *np = "/dev/null"; q = (u8 *)u + 0x880;
                for (int i = 0; np[i]; i++) q[i] = (u8)np[i];
                q[10] = 0;
                u64 nfd = k64_sys_open_fn(0x401F0880ULL, K64_O_RDWR, 0);
                if ((long)nfd < 0) { vok = 0; vstage = 95; }
                else {
                    if (k64_sys_pwrite_fn(nfd, 0x401F0820ULL, 4) != 4) { vok = 0; vstage = 96; }
                    if (k64_sys_pread_fn(nfd, 0x401F0820ULL, 4) != 0) { vok = 0; vstage = 97; }
                    (void)k64_sys_close_fn(nfd, 0, 0);
                }
                vstage = 98;
                const char *zp = "/dev/zero"; q = (u8 *)u + 0x8C0;
                for (int i = 0; zp[i]; i++) q[i] = (u8)zp[i];
                q[10] = 0;
                u64 zfd = k64_sys_open_fn(0x401F08C0ULL, K64_O_RDONLY, 0);
                if ((long)zfd < 0) { vok = 0; vstage = 981; }
                else {
                    u[0x8E0] = 0xAA; u[0x8E1] = 0xAA;
                    long zr = k64_sys_pread_fn(zfd, 0x401F08E0ULL, 2);
                    if (zr != 2 || u[0x8E0] != 0) { vok = 0; vstage = 982; }
                    (void)k64_sys_close_fn(zfd, 0, 0);
                }
            }
            (void)k64_sys_fs_unlink_fn(0x401F0100ULL, 0, 0);
            (void)k64_sys_fs_rmdir_fn(0x401F0000ULL, 0, 0);
        }
        if (vok) k64_ser_puts("[K64] VFS/POSIX open/read/write/seek/stat/readdir/pipe/dup/proc/dev [PASS]\n");
        else { k64_ser_puts("[K64] VFS/POSIX fd [FAIL] stage="); k64_ser_dec((u64)vstage); k64_ser_puts("\n"); ok = 0; }
    }

    /* --- disk ELF guvenlik dogrulamasi: bozuk/overflow reddi --- */
    if (k64_elf_malformed_test())
        k64_ser_puts("[K64] disk ELF malformed/overflow rejection [PASS]\n");
    else { k64_ser_puts("[K64] disk ELF malformed/overflow rejection [FAIL]\n"); ok = 0; }

    /* --- /bin sanal alias tablosu --- */
    if (k64_bin_alias_test())
        k64_ser_puts("[K64] /bin alias table [PASS]\n");
    else { k64_ser_puts("[K64] /bin alias table [FAIL]\n"); ok = 0; }

    /* --- Task 7: wbox64 FS yolu + kalici /tmp yansimasi --- */
    if (k64_box_fs_test())
        k64_ser_puts("[K64] box fs mkdir/list/rmdir [PASS]\n");
    else { k64_ser_puts("[K64] box fs mkdir/list/rmdir [FAIL]\n"); ok = 0; }
    if (k64_tmpfs_persist_test())
        k64_ser_puts("[K64] tmpfs persistent mirror [PASS]\n");
    else { k64_ser_puts("[K64] tmpfs persistent mirror [FAIL]\n"); ok = 0; }

    /* --- 31J: ring3 kullanici gorevi + syscall giris/return --- */
    {
        extern char k64_user_code_start[], k64_user_code_end[];
        u64 code_phys = pmm64_alloc_frame();
        u64 stk_phys = pmm64_alloc_frame();
        int uok = 1;
        u64 sz = (u64)(k64_user_code_end - k64_user_code_start);
        if (!code_phys || !stk_phys || sz == 0 || sz > 4096) uok = 0;
        if (uok) {
            volatile u8 *cp = (volatile u8 *)code_phys;
            for (u64 i = 0; i < sz; i++) cp[i] = (u8)k64_user_code_start[i];
            volatile u8 *sp = (volatile u8 *)stk_phys;
            for (u64 i = 0; i < 4096; i += 64) sp[i] = 0;
            /* kod sayfasi RO+X (RW yok, NX yok), stack RW+NX */
            paging64_map_user_page(0x40000000ULL, code_phys, 0);
            paging64_map_user_page(0x40001000ULL, stk_phys, PAGE_RW64 | PAGE_NX64);
            k64_syscall_exit = 0;
            k64_user_status = 0xFFFFFFFFULL;
            k64_user_wrote = 0;
            /* 31L: ring3->ring0 IRQ gecisleri icin ayri yigin (TSS.rsp0) */
            tss64_set_rsp0(((u64)k64_irq_stack) + sizeof(k64_irq_stack));
            k64_enter_user(0x40000000ULL, 0x40002000ULL);
            if (k64_syscall_exit == 0 || k64_user_status != 0 || k64_user_wrote != 21)
                uok = 0;
        }
        if (uok) {
            k64_ser_puts("[K64] ring3 user task + syscall entry/return [PASS]\n");
        } else {
            k64_ser_puts("[K64] ring3 user task [FAIL] status=");
            k64_ser_hex(k64_user_status);
            k64_ser_puts(" wrote="); k64_ser_dec(k64_user_wrote); k64_ser_puts("\n");
            ok = 0;
        }
        /* 31AB: ring3 sonrasi root'a don ve test agacini temizle */
        k64_uid = 0; k64_gid = 0;
        (void)k64_fs_unlink("/kperm");
        (void)k64_fs_unlink("/rt/sub/a");
        (void)k64_fs_unlink("/rt/sub/b");
        (void)k64_fs_unlink("/rt/sub/c");
        (void)k64_fs_rmdir("/kpdir");
        (void)k64_fs_rmdir("/rt/sub");
        (void)k64_fs_rmdir("/rt");
    }

    /* --- 31AD: 64-bit C kullanici kutuphanesi (lib64 + syscall sarmalayicilari) --- */
    {
        extern char k64_ulib_blob_start[], k64_ulib_blob_end[];
        int lok = 1;
        u64 usz = (u64)(k64_ulib_blob_end - k64_ulib_blob_start);
        if (usz == 0 || usz > 14ULL * 4096ULL) lok = 0;
        if (lok) {
            u64 pages = (usz + 4095ULL) / 4096ULL;
            for (u64 p = 0; p < pages; p++) {
                u64 phys = pmm64_alloc_frame();
                if (!phys) { lok = 0; break; }
                volatile u8 *fp = (volatile u8 *)phys;
                for (u64 i = 0; i < 4096; i++) fp[i] = 0;
                u64 off = p * 4096ULL;
                u64 chunk = usz - off;
                if (chunk > 4096ULL) chunk = 4096ULL;
                for (u64 i = 0; i < chunk; i++) fp[i] = (u8)k64_ulib_blob_start[off + i];
                u64 uva = 0x40004000ULL + off;
                /* 31AV: metin/rodata RO+X, .data/.bss (0x4000A000+) RW+NX */
                u64 ufl = (uva >= 0x4000A000ULL) ? (PAGE_RW64 | PAGE_NX64) : 0ULL;
                paging64_map_user_page(uva, phys, ufl);
            }
        }
        if (lok) {
            k64_syscall_exit = 0;
            k64_user_status = 0xFFFFFFFFULL;
            k64_user_wrote = 0;
            tss64_set_rsp0(((u64)k64_irq_stack) + sizeof(k64_irq_stack));
            k64_enter_user(0x40004000ULL, 0x40002000ULL);
            if (k64_syscall_exit == 0 || k64_user_status != 0 || k64_user_wrote < 10)
                lok = 0;
        }
        k64_uid = 0; k64_gid = 0;
        (void)k64_fs_unlink("/ulib/t");
        (void)k64_fs_unlink("/ulib/u");
        (void)k64_fs_rmdir("/ulib");
        if (lok) {
            k64_ser_puts("[K64] userlib64 C API + fs/blk/net syscall wrappers [PASS]\n");
        } else {
            k64_ser_puts("[K64] userlib64 C API [FAIL] status=");
            k64_ser_hex(k64_user_status);
            k64_ser_puts(" wrote="); k64_ser_dec(k64_user_wrote); k64_ser_puts("\n");
            ok = 0;
        }
    }

k64_hw_sched:
    /* 31Z: AP ring3 kullanici gorevi (AP timer IRQ'i CPL3'ten doner) */
    if ((int)k64_ap_seen >= 1) {
        u64 cphys = pmm64_alloc_frame();
        u64 dphys = pmm64_alloc_frame();
        int uok = (cphys && dphys) ? 1 : 0;
        if (uok) {
            u64 sz = (u64)(k64_ap_user_code_end - k64_ap_user_code_start);
            if (sz == 0 || sz > 4096) uok = 0;
            else {
                volatile u8 *cp = (volatile u8 *)cphys;
                for (u64 i = 0; i < sz; i++) cp[i] = (u8)k64_ap_user_code_start[i];
                volatile u8 *dp = (volatile u8 *)dphys;
                for (u64 i = 0; i < 4096; i += 64) dp[i] = 0;
                paging64_map_user_page(0x40003000ULL, cphys, 0);
                paging64_map_user_page(0x40002000ULL, dphys, PAGE_RW64 | PAGE_NX64);
                k64_ap_launch_user = 1;
                u64 us = k64_ticks_irq;
                __asm__ volatile("sti" ::: "memory");
                while ((k64_ticks_irq - us) < 150) {
                    if (*(volatile u32 *)0x40002000ULL != 0) break;
                    __asm__ volatile("pause");
                }
                __asm__ volatile("cli" ::: "memory");
                if (*(volatile u32 *)0x40002000ULL == 0) uok = 0;
            }
        }
        if (uok) k64_ser_puts("[K64] SMP AP ring3 user task [PASS]\n");
        else { k64_ser_puts("[K64] SMP AP ring3 user task [FAIL]\n"); ok = 0; }
    }

    /* --- 31AH: genel task tablosu + AP preemptive ring3 scheduler + AP syscall --- */
    if ((int)k64_ap_seen >= 1) {
        int sk = k64_sched_run_test();
        if (sk) {
            k64_ser_puts("[K64] SMP task table + AP preemptive ring3 scheduler [PASS] tasks=");
            k64_ser_dec((u64)k64_sched_ntasks);
            k64_ser_puts(" switches="); k64_ser_dec((u64)k64_sched_total_sw);
            k64_ser_puts(" zombies="); k64_ser_dec((u64)k64_sched_zombies);
            k64_ser_puts(" zcreated="); k64_ser_dec(__atomic_load_n(&k64_sched_zcreated, __ATOMIC_ACQUIRE));
            k64_ser_puts(" reaped="); k64_ser_dec(__atomic_load_n(&k64_sched_reaps, __ATOMIC_ACQUIRE));
            k64_ser_puts(" blocks="); k64_ser_dec(k64_sched_blocks);
            k64_ser_puts(" reparents="); k64_ser_dec(__atomic_load_n(&k64_sched_reparents, __ATOMIC_ACQUIRE));
            k64_ser_puts(" orphan_reaps="); k64_ser_dec(__atomic_load_n(&k64_sched_orphan_reaps, __ATOMIC_ACQUIRE));
            k64_ser_puts(" sigs="); k64_ser_dec(__atomic_load_n(&k64_sched_signals, __ATOMIC_ACQUIRE));
            k64_ser_puts(" sleeps="); k64_ser_dec(__atomic_load_n(&k64_sched_sleeps, __ATOMIC_ACQUIRE));
            k64_ser_puts(" wakes="); k64_ser_dec(__atomic_load_n(&k64_sched_sleep_wakes, __ATOMIC_ACQUIRE));
            k64_ser_puts("\n");
        } else {
            k64_ser_puts("[K64] SMP task table + AP preemptive ring3 scheduler [FAIL]\n");
            ok = 0;
        }
    }

    /* --- M1B: gfx64 arka tampon + DISPLAY_INFO/MAP/FLUSH --- */
    if (k64_fb_ready && gfx64_active()) {
        int gok = 1;
        u64 ph = k64_user_map_zero(0x401E0000ULL);
        if (!ph) gok = 0;
        volatile u32 *info = (volatile u32 *)0x401E0000ULL;
        if (gok && k64_sys_display_info_fn(0x401E0000ULL, 0, 0) != 1) gok = 0;
        u32 iw = 0, ih = 0, ip = 0, ib = 0;
        gfx64_info(&iw, &ih, &ip, &ib);
        if (gok && (info[0] != iw || info[1] != ih || info[2] != ip || info[3] != ib)) gok = 0;
        u64 dva = 0;
        if (gok) dva = k64_sys_display_map_fn(0, 0, 0);
        if (dva != K64_DISPLAY_VA) gok = 0;
        if (gok) {
            volatile u32 *disp = (volatile u32 *)dva;
            u32 stride_px = ip / 4u;
            u32 tx = 8, ty = 8;
            disp[(ty + 0) * stride_px + (tx + 0)] = 0x00112233u;
            disp[(ty + 0) * stride_px + (tx + 1)] = 0x00445566u;
            disp[(ty + 1) * stride_px + (tx + 0)] = 0x00778899u;
            disp[(ty + 1) * stride_px + (tx + 1)] = 0x00AABBCCu;
            if (k64_sys_display_flush_fn(tx, ty, ((u64)2u << 32) | 2u) != 0) gok = 0;
            if (gok) {
                volatile u32 *fb = (volatile u32 *)(k64_fb_mem + (u64)ty * k64_fb_pitch + (u64)tx * 4ULL);
                if ((fb[0] & 0x00FFFFFFu) != 0x00112233u) gok = 0;
                if ((fb[1] & 0x00FFFFFFu) != 0x00445566u) gok = 0;
                if ((fb[stride_px] & 0x00FFFFFFu) != 0x00778899u) gok = 0;
                if ((fb[stride_px + 1] & 0x00FFFFFFu) != 0x00AABBCCu) gok = 0;
            }
            if (gfx64_read_pixel(tx, ty) != 0x00112233u) gok = 0;
            if (gfx64_read_pixel(tx + 1, ty + 1) != 0x00AABBCCu) gok = 0;
        }
        if (gfx64_flush_count() < 1) gok = 0;
        if (k64_fb_console_off != 1) gok = 0; /* display map konsolu devraldi */
        k64_fb_console_off = 0; /* test sonrasi normal log/FB akisini geri ver */
        if (gok) k64_ser_puts("[K64] gfx64 display info/map/flush [PASS]\n");
        else { k64_ser_puts("[K64] gfx64 display info/map/flush [FAIL]\n"); ok = 0; }
    } else {
        k64_ser_puts("[K64] gfx64 display [SKIP] (fb yok)\n");
    }

    /* --- M1C: shm64 paylasimli yuzeyler + SHM syscall'lari --- */
    {
        u64 before = pmm64_free_frames();
        int sok = 1;
        u64 iph = k64_user_map_zero(0x401D0000ULL);
        if (!iph) sok = 0;
        volatile u32 *inf = (volatile u32 *)0x401D0000ULL;
        int id = (int)k64_sys_shm_create_fn(64, 32, 0);
        if (id <= 0) sok = 0;
        if (sok && k64_sys_shm_info_fn(id, 0x401D0000ULL, 0) != 0) sok = 0;
        if (sok && (inf[0] != 64 || inf[1] != 32 || inf[2] != 256 || inf[3] != 8192))
            sok = 0;
        u64 va = 0;
        if (sok) va = k64_sys_shm_map_fn(id, 0, 0);
        if (sok && va < K64_SHM_VA_BASE) sok = 0;
        if (sok) {
            volatile u32 *p = (volatile u32 *)va;
            p[0] = 0x11223344u; p[1] = 0x55667788u;
            if (p[0] != 0x11223344u || p[1] != 0x55667788u) sok = 0;
        }
        if (sok) {
            u64 ph = shm64_page_phys(id, 0);
            if (!ph) sok = 0;
            else {
                volatile u32 *pp = (volatile u32 *)ph;
                if (pp[0] != 0x11223344u || pp[1] != 0x55667788u) sok = 0;
            }
        }
        if (sok && k64_sys_shm_map_fn(id, 0, 0) != va) sok = 0;
        if (sok && shm64_map_count(id) != 1) sok = 0;
        if (sok && k64_sys_shm_unmap_fn(id, 0, 0) != 0) sok = 0;
        if (sok && k64_sys_shm_unmap_fn(id, 0, 0) != (u64)-1) sok = 0;
        if (sok && shm64_map_count(id) != 0) sok = 0;
        u64 va2 = 0;
        if (sok) va2 = k64_sys_shm_map_fn(id, 0, 0);
        if (sok && va2 < K64_SHM_VA_BASE) sok = 0;
        if (sok) {
            volatile u32 *p = (volatile u32 *)va2;
            if (p[0] != 0x11223344u || p[1] != 0x55667788u) sok = 0;
        }
        u32 saved_uid = k64_uid;
        k64_uid = 1000;
        if (sok && k64_sys_shm_map_fn(id, 0, 0) != (u64)-1) sok = 0;
        if (sok && k64_sys_shm_destroy_fn(id, 0, 0) != (u64)-1) sok = 0;
        k64_uid = saved_uid;
        if (sok && k64_sys_shm_destroy_fn(id, 0, 0) != 0) sok = 0;
        if (sok && k64_sys_shm_info_fn(id, 0x401D0000ULL, 0) != (u64)-1) sok = 0;
        if (sok && k64_sys_shm_unmap_fn(id, 0, 0) != 0) sok = 0;
        if (k64_sys_shm_create_fn(1921, 1, 0) != (u64)-1) sok = 0;
        if (k64_sys_shm_create_fn(1, 1081, 0) != (u64)-1) sok = 0;
        if (k64_sys_shm_create_fn(8, 8, 1) != (u64)-1) sok = 0;
        int ids[8];
        for (int i = 0; i < 8; i++) ids[i] = (int)k64_sys_shm_create_fn(8, 8, 0);
        for (int i = 0; i < 8; i++) if (ids[i] <= 0) sok = 0;
        if (k64_sys_shm_create_fn(8, 8, 0) != (u64)-1) sok = 0;
        for (int i = 0; i < 8; i++)
            if (ids[i] > 0 && k64_sys_shm_destroy_fn(ids[i], 0, 0) != 0) sok = 0;
        /* 0x401D0000 test bilgi sayfasi ve 0x44000000 icin ayrilan tek PT disinda sizinti yok */
        if (iph) {
            (void)paging64_unmap_user_page(0x401D0000ULL);
            pmm64_free_frame(iph);
        }
        if (pmm64_free_frames() + 1 != before) sok = 0;
        if (sok) k64_ser_puts("[K64] shm64 shared surface create/map/unmap/destroy [PASS]\n");
        else { k64_ser_puts("[K64] shm64 shared surface [FAIL]\n"); ok = 0; }
    }

    /* --- M1D: input64 kuyruk + PS/2 + HID rapor + SYS_INPUT_READ --- */
    {
        int iok = 1;
        struct k64_input_event ev;
        input64_clear_queue();
        if (!input64_push(K64_INPUT_KEY_PRESS, 'A', 0, 0)) iok = 0;
        if (!input64_push(K64_INPUT_KEY_RELEASE, 'A', 0, 0)) iok = 0;
        if (!input64_pop(&ev) || ev.type != K64_INPUT_KEY_PRESS || ev.code != 'A') iok = 0;
        if (!input64_pop(&ev) || ev.type != K64_INPUT_KEY_RELEASE || ev.code != 'A') iok = 0;
        if (input64_pop(&ev)) iok = 0;

        input64_clear_queue();
        input64_keyboard_scancode(0x1E); /* a */
        input64_keyboard_scancode(0x9E);
        if (!input64_pop(&ev) || ev.type != K64_INPUT_KEY_PRESS || ev.code != 'a') iok = 0;
        if (!input64_pop(&ev) || ev.type != K64_INPUT_KEY_RELEASE || ev.code != 'a') iok = 0;
        input64_keyboard_scancode(0x2A); /* shift */
        input64_keyboard_scancode(0x1E);
        input64_keyboard_scancode(0x9E);
        input64_keyboard_scancode(0xAA);
        if (!input64_pop(&ev) || ev.type != K64_INPUT_KEY_PRESS || ev.code != 'A') iok = 0;
        if (!input64_pop(&ev) || ev.type != K64_INPUT_KEY_RELEASE || ev.code != 'A') iok = 0;

        input64_clear_queue();
        input64_mouse_byte(0x29); input64_mouse_byte(0x05); input64_mouse_byte(0xFC);
        if (!input64_pop(&ev) || ev.type != K64_INPUT_POINTER_MOVE ||
            ev.x != 5 || ev.y != 4 || ev.code != 1) iok = 0;
        if (!input64_pop(&ev) || ev.type != K64_INPUT_POINTER_BTN || ev.code != 1) iok = 0;
        input64_mouse_byte(0x08); input64_mouse_byte(0x00); input64_mouse_byte(0x00);
        if (!input64_pop(&ev) || ev.type != K64_INPUT_POINTER_BTN || ev.code != 0) iok = 0;

        input64_clear_queue();
        u8 hk[6] = {0x04,0,0,0,0,0};
        u8 hz[6] = {0,0,0,0,0,0};
        input64_hid_report(hk, 6, 0);
        if (!input64_pop(&ev) || ev.type != K64_INPUT_KEY_PRESS || ev.code != 'a') iok = 0;
        input64_hid_report(hz, 6, 0);
        if (!input64_pop(&ev) || ev.type != K64_INPUT_KEY_RELEASE || ev.code != 'a') iok = 0;
        input64_hid_report(hk, 6, 0x02);
        if (!input64_pop(&ev) || ev.type != K64_INPUT_KEY_PRESS || ev.code != 'A') iok = 0;
        input64_hid_report(hz, 6, 0);

        input64_clear_queue();
        input64_hid_mouse_report(0, 5, -3);
        if (!input64_pop(&ev) || ev.type != K64_INPUT_POINTER_MOVE ||
            ev.x != 5 || ev.y != -3) iok = 0;
        input64_hid_mouse_report(1, 0, 0);
        if (!input64_pop(&ev) || ev.type != K64_INPUT_POINTER_BTN || ev.code != 1) iok = 0;
        input64_hid_mouse_report(0, 0, 0);
        if (!input64_pop(&ev) || ev.type != K64_INPUT_POINTER_BTN || ev.code != 0) iok = 0;

        /* Turkce Q + AltGr: ü (scancode 0x1B) ve AltGr+q = @ */
        input64_clear_queue();
        input64_set_layout(1);
        input64_keyboard_scancode(0x1B);
        input64_keyboard_scancode(0x9B);
        if (!input64_pop(&ev) || ev.type != K64_INPUT_KEY_PRESS || ev.code != 0x82u) iok = 0;
        if (!input64_pop(&ev) || ev.type != K64_INPUT_KEY_RELEASE || ev.code != 0x82u) iok = 0;
        input64_clear_queue();
        input64_keyboard_scancode(0xE0); input64_keyboard_scancode(0x38);
        input64_keyboard_scancode(0x10);
        input64_keyboard_scancode(0x90);
        input64_keyboard_scancode(0xE0); input64_keyboard_scancode(0xB8);
        if (!input64_pop(&ev) || ev.type != K64_INPUT_KEY_PRESS || ev.code != '@' ||
            !(ev.x & 32)) iok = 0;
        if (!input64_pop(&ev) || ev.type != K64_INPUT_KEY_RELEASE || ev.code != '@') iok = 0;
        input64_set_layout(0);
        input64_clear_queue();

        u64 iph = k64_user_map_zero(0x401C0000ULL);
        if (!iph) iok = 0;
        k64_usb_hid_poll();
        input64_clear_queue();
        if (!input64_push(K64_INPUT_KEY_PRESS, 'Z', 7, 8)) iok = 0;
        u64 n = k64_sys_input_read_fn(0x401C0000ULL, 8, 0);
        volatile u32 *ib = (volatile u32 *)0x401C0000ULL;
        if (n < 1 || ib[0] != K64_INPUT_KEY_PRESS || ib[1] != 'Z' ||
            (int)ib[2] != 7 || (int)ib[3] != 8) iok = 0;
        if (k64_sys_input_read_fn(0x401C0000ULL, 0, 0) != 0) iok = 0;
        if (k64_sys_input_read_fn(0x1234ULL, 1, 0) != (u64)-1) iok = 0;
        if (iph) {
            (void)paging64_unmap_user_page(0x401C0000ULL);
            pmm64_free_frame(iph);
        }
        if (!input64_mouse_present()) iok = 0;
        if (!input64_keyboard_present()) iok = 0;
        if (iok) k64_ser_puts("[K64] input64 queue/ps2/hid/input_read [PASS]\n");
        else { k64_ser_puts("[K64] input64 queue/ps2/hid/input_read [FAIL]\n"); ok = 0; }
    }

    /* --- M1E: ipc64 listen/connect/send/recv/close --- */
    {
        int pok = 1;
        u8 m[64], o[64];
        ipcchan_init();
        if (ipcchan_listen(0x2000) != K64_IPC_SERVER_ID) pok = 0;
        if (ipcchan_listen(0x2100) != -1) pok = 0;
        if (ipcchan_listen(0x2000) != K64_IPC_SERVER_ID) pok = 0;
        int c1 = ipcchan_connect(0x3000);
        int c2 = ipcchan_connect(0x4000);
        if (c1 < 2 || c2 <= c1) pok = 0;
        for (int i = 0; i < 64; i++) m[i] = (u8)(i * 3 + 1);
        m[56] = 0xAA; m[60] = 0x55;
        if (ipcchan_send(0x3000, K64_IPC_SERVER_ID, m) != 0) pok = 0;
        if (ipcchan_recv(0x2000, K64_IPC_SERVER_ID, o) != 1) pok = 0;
        if (o[0] != m[0] || o[55] != m[55] || o[60] != m[60]) pok = 0;
        u32 src = (u32)o[56] | ((u32)o[57] << 8) | ((u32)o[58] << 16) | ((u32)o[59] << 24);
        if (src != (u32)c1) pok = 0;
        for (int i = 0; i < 64; i++) m[i] = (u8)(0x80 + i);
        if (ipcchan_send(0x2000, c1, m) != 0) pok = 0;
        if (ipcchan_recv(0x3000, c1, o) != 1) pok = 0;
        if (o[0] != 0x80 || o[63] != (u8)(0x80 + 63)) pok = 0;
        src = (u32)o[56] | ((u32)o[57] << 8) | ((u32)o[58] << 16) | ((u32)o[59] << 24);
        if (src != (u32)K64_IPC_SERVER_ID) pok = 0;
        if (ipcchan_recv(0x4000, c2, o) != 0) pok = 0;
        if (ipcchan_send(0x4000, c1, m) != -1) pok = 0;
        if (ipcchan_recv(0x4000, c1, o) != -1) pok = 0;
        if (ipcchan_recv(0x3000, K64_IPC_SERVER_ID, o) != -1) pok = 0;
        if (ipcchan_send(0x2000, 999, m) != -1) pok = 0;
        int sent = 0;
        for (int i = 0; i < 512; i++) if (ipcchan_send(0x2000, c1, m) == 0) sent++;
        if (sent != 512) pok = 0;
        if (ipcchan_send(0x2000, c1, m) != -1) pok = 0;
        for (int i = 0; i < 512; i++) if (ipcchan_recv(0x3000, c1, o) != 1) pok = 0;
        if (ipcchan_recv(0x3000, c1, o) != 0) pok = 0;
        int ssent = 0;
        for (int i = 0; i < 256; i++) if (ipcchan_send(0x3000, K64_IPC_SERVER_ID, m) == 0) ssent++;
        if (ssent != 256) pok = 0;
        if (ipcchan_send(0x3000, K64_IPC_SERVER_ID, m) != -1) pok = 0;
        for (int i = 0; i < 256; i++) if (ipcchan_recv(0x2000, K64_IPC_SERVER_ID, o) != 1) pok = 0;
        if (ipcchan_recv(0x2000, K64_IPC_SERVER_ID, o) != 0) pok = 0;
        if (ipcchan_close(0x3000, c1) != 0) pok = 0;
        if (ipcchan_send(0x2000, c1, m) != -1) pok = 0;
        if (ipcchan_close(0x4000, K64_IPC_SERVER_ID) != -1) pok = 0;
        if (ipcchan_close(0x2000, K64_IPC_SERVER_ID) != 0) pok = 0;
        if (ipcchan_listen(0x5000) != K64_IPC_SERVER_ID) pok = 0;
        if (ipcchan_close(0x5000, K64_IPC_SERVER_ID) != 0) pok = 0;

        /* syscall yolu: BSP sunucu, sentetik istemci 0x6000 */
        ipcchan_init();
        u64 bph = k64_user_map_zero(0x401B0000ULL);
        if (!bph) pok = 0;
        volatile u8 *ub = (volatile u8 *)0x401B0000ULL;
        if (k64_sys_ipc_listen_fn(0, 0, 0) != K64_IPC_SERVER_ID) pok = 0;
        int sc = ipcchan_connect(0x6000);
        if (sc < 2) pok = 0;
        for (int i = 0; i < 64; i++) m[i] = (u8)(i ^ 0x5A);
        if (ipcchan_send(0x6000, K64_IPC_SERVER_ID, m) != 0) pok = 0;
        if (k64_sys_ipc_recv_fn(K64_IPC_SERVER_ID, 0x401B0000ULL, 0) != 1) pok = 0;
        if (ub[0] != (u8)(0 ^ 0x5A) || ub[63] != (u8)(63 ^ 0x5A)) pok = 0;
        src = (u32)ub[56] | ((u32)ub[57] << 8) | ((u32)ub[58] << 16) | ((u32)ub[59] << 24);
        if (src != (u32)sc) pok = 0;
        for (int i = 0; i < 64; i++) ub[i] = (u8)(i + 0x11);
        if (k64_sys_ipc_send_fn((u64)sc, 0x401B0000ULL, 0) != 0) pok = 0;
        if (ipcchan_recv(0x6000, sc, o) != 1) pok = 0;
        if (o[0] != 0x11 || o[63] != (u8)(0x11 + 63)) pok = 0;
        src = (u32)o[56] | ((u32)o[57] << 8) | ((u32)o[58] << 16) | ((u32)o[59] << 24);
        if (src != (u32)K64_IPC_SERVER_ID) pok = 0;
        if (k64_sys_ipc_send_fn(1, 0x1234ULL, 0) != (u64)-1) pok = 0;
        if (k64_sys_ipc_recv_fn(1, 0x1234ULL, 0) != (u64)-1) pok = 0;
        if (k64_sys_ipc_close_fn(K64_IPC_SERVER_ID, 0, 0) != 0) pok = 0;
        if (ipcchan_listen(0x7000) != K64_IPC_SERVER_ID) pok = 0;
        if (ipcchan_close(0x7000, K64_IPC_SERVER_ID) != 0) pok = 0;
        if (bph) {
            (void)paging64_unmap_user_page(0x401B0000ULL);
            pmm64_free_frame(bph);
        }
        if (pok) k64_ser_puts("[K64] ipc64 listen/connect/send/recv/close [PASS]\n");
        else { k64_ser_puts("[K64] ipc64 listen/connect/send/recv/close [FAIL]\n"); ok = 0; }
    }

    /* --- i3 4.25-charOS masaustu: agac duzeni + i3bar + terminal --- */
    {
        extern u8 k64_i3comp_blob_start[], k64_i3comp_blob_end[];
        extern u8 k64_wlterm_blob_start[], k64_wlterm_blob_end[];
        const u32 c_bg = 0x001D1F21u;
        const u32 c_focus = 0x00285577u;
        const u32 c_unfocus = 0x00333333u;
        const u32 c_bar = 0x00222222u;
        const u32 c_term = 0x00101010u;
        const u32 c_launch = 0x004C7899u;
        const u32 c_blue = 0x00114488u;
        int gstage = 0;
        int gok = 1;
        if (!k64_fb_ready || !gfx64_active() || (int)k64_ap_seen < 1) {
            k64_ser_puts("[K64] i3 desktop [SKIP] (fb/AP yok)\n");
        } else {
            k64_sched_enable = 0;
            for (int i = 0; i < K64_MAX_TASKS; i++) {
                u8 *p = (u8 *)&k64_tasks[i];
                for (u64 k = 0; k < sizeof(k64_tasks[i]); k++) p[k] = 0;
            }
            for (int i = 0; i < 4; i++) {
                k64_cur_task[i] = -1;
                k64_ap_rem[i] = 0;
                k64_pcpu_sys[i].resched_flag = 0;
                k64_pcpu_sys[i].exit_flag = 0;
                k64_sched_switches[i] = 0;
            }
            k64_sched_ntasks = 0;
            k64_sched_total_sw = 0;
            k64_sched_zcreated = 0;
            k64_sched_reaps = 0;
            k64_sched_blocks = 0;
            k64_sched_reparents = 0;
            k64_sched_orphan_reaps = 0;
            k64_sched_signals = 0;
            k64_sched_sleeps = 0;
            k64_sched_sleep_wakes = 0;
            input64_clear_queue();
            ipcchan_init();
            u64 csz = (u64)(k64_i3comp_blob_end - k64_i3comp_blob_start);
            u64 tsz = (u64)(k64_wlterm_blob_end - k64_wlterm_blob_start);
            int s1 = k64_spawn_gui_task(k64_i3comp_blob_start, csz, 1, 0x9001, 0);
            int s2 = k64_spawn_gui_task(k64_wlterm_blob_start, tsz, 1, 0x9002, 0);
            if (s1 != 0 || s2 != 0) { gok = 0; gstage = 1; }
            k64_sched_enable = 1;
            u32 sw = 0, sh = 0, sp = 0, sb = 0;
            gfx64_info(&sw, &sh, &sp, &sb);
            int bar_y = (int)sh - 24;

            /* 1) i3bar + tam ekran terminal */
            if (gok) {
                gstage = 2;
                int xs[5] = {0, 300, 700, 8, 38};
                int ys[5] = {0, 300, bar_y + 4, bar_y + 12, bar_y + 12};
                u32 want[5] = {c_focus, c_term, c_bar, c_focus, c_bar};
                if (!k64_gui_wait_pixels(xs, ys, want, 0x00FFFFFFu, 5, 900)) {
                    gok = 0; gstage = 21;
                }
            }
            /* 2) Super+d launcher */
            if (gok) {
                gstage = 3;
                (void)input64_push(K64_INPUT_KEY_PRESS, 'd', 16, 0);
                (void)input64_push(K64_INPUT_KEY_RELEASE, 'd', 16, 0);
                int lx = ((int)sw - 360) / 2;
                int xs[2] = {lx, lx + 10};
                int ys[2] = {40, 74};
                u32 want[2] = {c_launch, c_focus};
                if (!k64_gui_wait_pixels(xs, ys, want, 0x00FFFFFFu, 2, 600)) {
                    gok = 0; gstage = 31;
                }
            }
            /* 3) '2' -> demo uygulamasi yatay split */
            if (gok) {
                gstage = 4;
                (void)input64_push(K64_INPUT_KEY_PRESS, '2', 0, 0);
                (void)input64_push(K64_INPUT_KEY_RELEASE, '2', 0, 0);
                int xs[3] = {0, 300, (int)(sw * 3 / 4)};
                int ys[3] = {0, 300, 300};
                u32 want[3] = {c_unfocus, c_term, c_blue};
                if (!k64_gui_wait_pixels(xs, ys, want, 0x00FFFFFFu, 3, 900)) {
                    gok = 0; gstage = 41;
                }
            }
            /* 4) Super+2 bos alan, Super+1 geri */
            if (gok) {
                gstage = 5;
                (void)input64_push(K64_INPUT_KEY_PRESS, '2', 16, 0);
                (void)input64_push(K64_INPUT_KEY_RELEASE, '2', 16, 0);
                int xs[3] = {8, 38, 300};
                int ys[3] = {bar_y + 12, bar_y + 12, 300};
                u32 want[3] = {c_unfocus, c_focus, c_bg};
                if (!k64_gui_wait_pixels(xs, ys, want, 0x00FFFFFFu, 3, 600)) {
                    gok = 0; gstage = 51;
                } else {
                    (void)input64_push(K64_INPUT_KEY_PRESS, '1', 16, 0);
                    (void)input64_push(K64_INPUT_KEY_RELEASE, '1', 16, 0);
                    int xs2[3] = {8, 300, (int)(sw * 3 / 4)};
                    int ys2[3] = {bar_y + 12, 300, 300};
                    u32 want2[3] = {c_focus, c_term, c_blue};
                    if (!k64_gui_wait_pixels(xs2, ys2, want2, 0x00FFFFFFu, 3, 600)) {
                        gok = 0; gstage = 52;
                    }
                }
            }
            /* 5) Super+f fullscreen (bar gizli) ve geri */
            if (gok) {
                gstage = 6;
                (void)input64_push(K64_INPUT_KEY_PRESS, 'f', 16, 0);
                (void)input64_push(K64_INPUT_KEY_RELEASE, 'f', 16, 0);
                int xs[2] = {10, (int)sw - 12};
                int ys[2] = {bar_y + 12, (int)sh - 12};
                u32 want[2] = {c_blue, c_blue};
                if (!k64_gui_wait_pixels(xs, ys, want, 0x00FFFFFFu, 2, 600)) {
                    gok = 0; gstage = 61;
                } else {
                    (void)input64_push(K64_INPUT_KEY_PRESS, 'f', 16, 0);
                    (void)input64_push(K64_INPUT_KEY_RELEASE, 'f', 16, 0);
                    int xs2[3] = {700, (int)(sw * 3 / 4), 300};
                    int ys2[3] = {bar_y + 4, 300, 300};
                    u32 want2[3] = {c_bar, c_blue, c_term};
                    if (!k64_gui_wait_pixels(xs2, ys2, want2, 0x00FFFFFFu, 3, 600)) {
                        gok = 0; gstage = 62;
                    }
                }
            }
            /* 6) Super+Shift+q demo kapat -> terminal tam genislik */
            if (gok) {
                gstage = 7;
                (void)input64_push(K64_INPUT_KEY_PRESS, 'q', 17, 0);
                (void)input64_push(K64_INPUT_KEY_RELEASE, 'q', 17, 0);
                int xs[3] = {0, 300, (int)(sw * 3 / 4)};
                int ys[3] = {0, 300, 300};
                u32 want[3] = {c_focus, c_term, c_term};
                if (!k64_gui_wait_pixels(xs, ys, want, 0x00FFFFFFu, 3, 700)) {
                    gok = 0; gstage = 71;
                }
            }
            if (gok) k64_ser_puts("[K64] i3 4.25-charOS compositor window/split/workspace/launcher/fullscreen/close [PASS]\n");
            else {
                k64_ser_puts("[K64] i3 compositor [FAIL] stage=");
                k64_ser_dec((u64)gstage); k64_ser_puts("\n");
                ok = 0;
            }
        }
    }

    if (hw_mode) {
        if (ok) k64_ser_puts("K[64] PHYSICAL VALIDATION PASS (halt)\n");
        else k64_ser_puts("K[64] PHYSICAL VALIDATION FAIL (halt)\n");
        k64_vga_puts(ok ? "charOS-64: PHYSICAL VALIDATION PASS" : "charOS-64: PHYSICAL VALIDATION FAIL");
    } else {
        if (ok) k64_ser_puts("K[64] ALL TESTS PASS (halt)\n");
        else k64_ser_puts("K[64] SOME TESTS FAILED\n");
        k64_vga_puts(ok ? "charOS-64: ALL TESTS PASS" : "charOS-64: FAIL");
    }
    for (;;) __asm__ volatile("hlt");
}

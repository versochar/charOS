#include <core/syscall.h>
#include <core/idt.h>
#include <core/isr.h>
#include <process/task.h>
#include <drivers/vga.h>
#include <drivers/serial.h>
#include <drivers/keyboard.h>
#include <drivers/timer.h>
#include <memory/paging.h>
#include <fs/chfs.h>
#include <fs/diskfs.h>
#include <drivers/blk.h>
#include <process/pipe.h>
#include <process/fork.h>
#include <process/cap.h>
#include <process/sandbox.h>
#include <process/signal.h>
#include <core/doc.h>
#include <core/abi.h>
#include <core/auth.h>
#include <core/cpu_sec.h>
#include <security/lsm.h>
#include <memory/mmap.h>
#include <memory/pae.h>
#include <memory/pmm.h>
#include <memory/kheap.h>
#include <fs/vfs_core.h>
#include <fs/diskfs_vfs.h>
#include <fs/chfs_vfs.h>
#include <net/socket.h>
#include <drivers/input.h>
#include <drivers/vt.h>
#include <string.h>

/* User stack için dışarıdan gelen - 6B'de kullanılacak */
extern void jump_to_user_mode(uint32_t entry, uint32_t stack);

/* Pipe için global buffer (9A) */
static struct pipe_buf global_pipe __attribute__((used));

/* 11C-1: fs_read/fs_write bounce buffer - kullanıcı buffer'ını doğrudan kernel'a
   memcpy'lemek yerine, sınırlı ve daima map edilmiş kernel buffer'ına kopyala.
   Bu, kullanıcı buffer'ının sayfa sınırını aşıp sayfa map yokken page fault
   atmasını veya heap'i bozmasını engeller. */
#define BOUNCE_SIZE 32768
static uint8_t bounce_buf[BOUNCE_SIZE];

/* Syscall tablosu */
typedef uint32_t (*syscall_fn_t)(uint32_t, uint32_t, uint32_t);
static syscall_fn_t syscall_table[256] = {0};

/* int 0x80 handler stub - assembly */
extern void syscall_stub(void);

static int is_user_buf_valid(uint32_t addr, uint32_t len) {
    if (!addr || len > 4096) return 0;
    if (addr < 0x400000) return 0; // kernel altı erişim engelle
    /* Buffer boyunca her sayfa map edilmiş olmalı - tek ilk-sayfa kontrolü yetmez */
    uint32_t end = addr + len;
    for (uint32_t a = addr; a < end; a += 0x1000) {
        if (!paging_get_phys(a)) return 0;
    }
    if (!paging_get_phys(end - 1)) return 0; // son byte da map edilmiş olmalı
    return 1;
}

/* 17B: büyük disk transferleri için bounce-sınırlı doğrulama (32KB).
 * copy_* ve dfsave/dfload/dflist kullanır; diğer syscall'lar kendi
 * 4KB sınırlarını çağrı başında uygular. */
static int is_user_buf_valid_big(uint32_t addr, uint32_t len) {
    if (!addr || len > BOUNCE_SIZE) return 0;
    if (addr < 0x400000) return 0;
    uint32_t end = addr + len;
    for (uint32_t a = addr; a < end; a += 0x1000) {
        if (!paging_get_phys(a)) return 0;
    }
    if (!paging_get_phys(end - 1)) return 0;
    return 1;
}

/* 11C-1: User'dan kernel bounce buffer'a güvenli kopyalama (sayfa sayfa doğrula) */
static int copy_from_user(uint32_t user_ptr, void* dst, uint32_t len) {
    if (!is_user_buf_valid_big(user_ptr, len)) return -1;
    /* 3C: SMAP aktifken kullanıcı sayfasına erişim yalnız AC=1 (STAC) ile */
    cpu_sec_stac();
    memcpy(dst, (const void*)user_ptr, len);
    cpu_sec_clac();
    return 0;
}

/* 11C-1: Kernel buffer'dan user adrese güvenli kopyalama */
static int copy_to_user(uint32_t user_ptr, const void* src, uint32_t len) {
    if (!is_user_buf_valid_big(user_ptr, len)) return -1;
    cpu_sec_stac();
    memcpy((void*)user_ptr, src, len);
    cpu_sec_clac();
    return 0;
}

/* 11C-2: NUL-sonlu user string'ini sınırlı kernel tamponuna kopyala.
 * Her bayt erişilmeden önce o sayfanın map'li olduğu doğrulanır; kernel
 * adres uzayından (addr < 0x400000) okuma reddedilir. Dönüş: uzunluk / -1. */
static int copy_user_str(uint32_t uptr, char* dst, int max) {
    if (!uptr || !dst || max <= 0) return -1;
    if (uptr < 0x400000) return -1; /* asla kernel belleğinden okuma */
    const char* up = (const char*)uptr;
    cpu_sec_stac();
    for (int n = 0; n < max - 1; n++) {
        if (!paging_get_phys(uptr + n)) { cpu_sec_clac(); return -1; }
        char c = up[n];
        dst[n] = c;
        if (c == '\0') { cpu_sec_clac(); return n; }
    }
    cpu_sec_clac();
    dst[max - 1] = '\0';
    return -1; /* NUL yok: çok uzun */
}

/* 17: diskfs yolunu user'dan kernel'a kopyala (25 baytlık kname'e). Dönüş: uzunluk / -1 */
static int df_copy_path(uint32_t uname, char* kname) {
    return copy_user_str(uname, kname, 25);
}

/* 12B: Aktif syscall trap frame - sys_fork buradan child state'i kopyalar */
static struct registers* syscall_cur_regs = 0;
struct registers* syscall_get_regs(void) { return syscall_cur_regs; }

/* İlk implementasyonlar */
static uint32_t sys_write(uint32_t fd, uint32_t buf, uint32_t count) {
    if (count > 4096) count = 4096; // bounce buffer sınırı
    /* 19C: önce fd tablosu — dup2 ile pipe/dosyaya yönlendirilmiş 1/2
     * tablo yolundan gider (sys_read'deki fd-0 deseni). Console sadeece
     * hâlâ FD_CONSOLE olan 1/2'ye düşer. */
    struct task* _wc = task_current();
    int wredir = (_wc && fd < 16 && _wc->fd_table[fd].valid &&
        (_wc->fd_table[fd].type == FD_PIPE || _wc->fd_table[fd].type == FD_FILE));
    if (!wredir && (fd == 1 || fd == 2)) { // stdout/stderr
        if (!is_user_buf_valid(buf, count)) {
            serial_puts("[write] invalid buf=0x"); serial_puthex(buf); serial_puts(" count="); serial_puthex(count); serial_puts(" pid="); serial_puthex(task_current()->pid); serial_puts("\n");
            return (uint32_t)-1;
        }
        /* write() tam count bayt yazmalı: gömülü NUL'da durmak ikili
         * çıktıyı (pipe/protokol/derlenmiş veri) sessizce kırpıyordu. */
        const char* str = (const char*)buf;
        cpu_sec_stac();
        for (uint32_t i = 0; i < count; i++) {
            char ch = str[i];
            vga_putc(ch);
            serial_putc(ch);
        }
        cpu_sec_clac();
        /* 19K: konsol modunda (text VT aktif) framebuffer'a satır olarak bas —
         * userland sh çıktısı ekranda görünsün. Tek render (performans). */
        if (vt_active() != VT_GUI &&
            copy_from_user(buf, bounce_buf, count) == 0)
            vt_write_n(vt_active(), (const char*)bounce_buf, (int)count);
        return count;
    }
    // 12D: pipe ise blocking write
    struct task* cur = task_current();
    if (cur && fd < 16 && cur->fd_table[fd].valid && cur->fd_table[fd].type == FD_PIPE) {
        if (!is_user_buf_valid(buf, count)) return (uint32_t)-1;
        if (copy_from_user(buf, bounce_buf, count) != 0) return (uint32_t)-1;
        struct pipe* p = cur->fd_table[fd].pipe;
        if (!p || !cur->fd_table[fd].pipe_write) return (uint32_t)-1; // read end'e yazılamaz
        return (uint32_t)pipe_write_block(p, (const char*)bounce_buf, (int)count);
    }
    // File descriptor yazma: kullanıcı buffer'ını kernel bounce buffer'a kopyala,
    // fs_write yalnızca daima-map'lı bounce buffer ile çalışsın (heap koruması).
    if (copy_from_user(buf, bounce_buf, count) != 0) return (uint32_t)-1;
    return (uint32_t)fs_write((int)fd, (const char*)bounce_buf, (int)count);
}

static uint32_t sys_read(uint32_t fd, uint32_t buf, uint32_t count) {
    if (count > 4096) count = 4096; // bounce buffer sınırı
    // 12D: fd 0 sorgusuz klavye DEĞİL - önce tabloya bak; valid FILE/PIPE ise
    // o yol işler (19B: pipe duplı stdin klavyeye düşmemeli). OPEN artık
    // 0/1/2 vermez ama fork öncesi açılanlar/dup2 ile taşınanlar olabilir.
    if (fd == 0) {
        struct task* _rc = task_current();
        if (_rc && fd < 16 && _rc->fd_table[fd].valid &&
            (_rc->fd_table[fd].type == FD_FILE || _rc->fd_table[fd].type == FD_PIPE)) {
            // aşağıda genel file/pipe yolu işler
        } else {
            if (!is_user_buf_valid(buf, count)) return (uint32_t)-1;
            char* dest = (char*)buf;
            uint32_t i = 0;
            while (i < count) {
                char c = keyboard_getchar();
                cpu_sec_stac();
                dest[i] = c;
                cpu_sec_clac();
                i++;
                if (c == '\n') break;
            }
            return i;
        }
    }
    // 12D: pipe ise blocking read
    struct task* cur = task_current();
    if (cur && fd < 16 && cur->fd_table[fd].valid && cur->fd_table[fd].type == FD_PIPE) {
        if (!is_user_buf_valid(buf, count)) return (uint32_t)-1;
        struct pipe* p = cur->fd_table[fd].pipe;
        if (!p || cur->fd_table[fd].pipe_write) return (uint32_t)-1; // write end'den okunamaz
        int n = pipe_read_block(p, (char*)bounce_buf, (int)count);
        if (n <= 0) return (uint32_t)n;
        if (copy_to_user(buf, bounce_buf, (uint32_t)n) != 0) return (uint32_t)-1;
        return (uint32_t)n;
    }
    // File descriptor'dan okuma: fs_read kernel bounce buffer'a yazsın, sonra
    // kullanıcı adresine güvenli kopyala.
    int n = fs_read((int)fd, (char*)bounce_buf, (int)count);
    if (n <= 0) return (uint32_t)n;
    if (copy_to_user(buf, bounce_buf, (uint32_t)n) != 0) return (uint32_t)-1;
    return (uint32_t)n;
}

static uint32_t sys_getpid(uint32_t a, uint32_t b, uint32_t c) {
    (void)a; (void)b; (void)c;
    struct task* cur = task_current();
    if (!cur) return 0;
    return (uint32_t)cur->pid;
}

static uint32_t sys_exit(uint32_t status, uint32_t a, uint32_t b) {
    (void)a; (void)b;
    vga_puts("[SYSCALL] exit status "); vga_putdec(status); vga_puts("\n");
    serial_puts("[SYSCALL] exit "); serial_puthex(status); serial_puts("\n");
    struct task* cur = task_current();
    if (cur) cur->exit_status = (int)status;
    task_exit(); // Dönmeyecek
    return 0;
}

static uint32_t sys_yield(uint32_t a, uint32_t b, uint32_t c) {
    (void)a; (void)b; (void)c;
    schedule();
    return 0;
}

static uint32_t sys_getticks(uint32_t a, uint32_t b, uint32_t c) {
    (void)a; (void)b; (void)c;
    return timer_get_ticks();
}

/* 20A: Process listesi — "pid name state prio uid gid\n" satırları.
 * input.c'deki is_user_buf_valid ve task_list arayüzünü kullanır. */
static void tasklist_dec(char* buf, uint32_t* pos, uint32_t max,
                         uint32_t v) {
    char rev[11];
    int r = 0;
    if (v == 0) rev[r++] = '0';
    while (v && r < 10) { rev[r++] = '0' + (v % 10); v /= 10; }
    while (r > 0 && *pos < max - 1) buf[(*pos)++] = rev[--r];
}
static void tasklist_str(char* buf, uint32_t* pos, uint32_t max,
                         const char* s) {
    while (*s && *pos < max - 1) buf[(*pos)++] = *s++;
}
static uint32_t sys_tasklist(uint32_t ubuf, uint32_t maxlen, uint32_t c) {
    (void)c;
    extern struct task* task_list;
    if (maxlen == 0 || maxlen > 2048) return (uint32_t)-1;
    if (!is_user_buf_valid(ubuf, (uint32_t)maxlen)) return (uint32_t)-1;
    static char kbuf[2048];
    uint32_t pos = 0;
    struct task* t = task_list;
    while (t && pos + 32 < maxlen) {
        tasklist_dec(kbuf, &pos, maxlen, (uint32_t)t->pid);
        tasklist_str(kbuf, &pos, maxlen, " ");
        tasklist_str(kbuf, &pos, maxlen, t->name);
        tasklist_str(kbuf, &pos, maxlen, " state=");
        tasklist_dec(kbuf, &pos, maxlen, (uint32_t)t->state);
        tasklist_str(kbuf, &pos, maxlen, " prio=");
        tasklist_dec(kbuf, &pos, maxlen, (uint32_t)t->priority);
        tasklist_str(kbuf, &pos, maxlen, " uid=");
        tasklist_dec(kbuf, &pos, maxlen, (uint32_t)t->uid);
        tasklist_str(kbuf, &pos, maxlen, " gid=");
        tasklist_dec(kbuf, &pos, maxlen, (uint32_t)t->gid);
        tasklist_str(kbuf, &pos, maxlen, "\n");
        t = t->next;
    }
    if (pos > 0) {
        kbuf[pos] = 0;
        if (copy_to_user(ubuf, kbuf, (uint32_t)(pos + 1)) != 0) return (uint32_t)-1;
    }
    return (uint32_t)(pos + 1);
}

static uint32_t sys_open(uint32_t path, uint32_t mode, uint32_t a) {
    (void)a;
    /* 11C-2: kullanıcı pointer'ını doğrudan FS'e verme - kernel tamponuna kopyala */
    char kpath[FS_MAX_PATH];
    if (copy_user_str(path, kpath, sizeof(kpath)) < 0) return (uint32_t)-1;
    if (lsm_file_open(kpath, (int)mode) != 0) return (uint32_t)-1;
    return (uint32_t)fs_open(kpath, (int)mode);
}

static uint32_t sys_close(uint32_t fd, uint32_t a, uint32_t b) {
    (void)a; (void)b;
    /* 5.2: soket fd'si kapatma */
    struct task* cur = task_current();
    if (cur && fd < 16 && cur->fd_table[fd].valid &&
        cur->fd_table[fd].type == FD_SOCKET) {
        int sid = cur->fd_table[fd].sock_id;
        cur->fd_table[fd].valid = 0;
        cur->fd_table[fd].type = FD_NONE;
        cur->fd_table[fd].sock_id = -1;
        sock_close(sid);
        return 0;
    }
    return (uint32_t)fs_close((int)fd);
}

static uint32_t sys_fork(uint32_t a, uint32_t b, uint32_t c) {
    (void)a; (void)b; (void)c;
    if (!syscall_cur_regs) return (uint32_t)-1;
    struct task* child = fork_task(syscall_cur_regs);
    return (child) ? (uint32_t)child->pid : (uint32_t)-1;
}

/* 12D: Blocking pipe syscall - pipefd[2] için iki fd oluştur */
static uint32_t sys_pipe(uint32_t pipefd, uint32_t b, uint32_t c) {
    (void)b; (void)c;
    if (!pipefd || !is_user_buf_valid(pipefd, 8)) return (uint32_t)-1;
    struct pipe* p = pipe_create();
    if (!p) return (uint32_t)-1;
    struct task* cur = task_current();
    if (!cur) { pipe_destroy(p); return (uint32_t)-1; }
    int fd0 = -1, fd1 = -1;
    for (int i = 0; i < 16; i++) if (!cur->fd_table[i].valid) { fd0 = i; break; }
    if (fd0 < 0) { pipe_destroy(p); return (uint32_t)-1; }
    cur->fd_table[fd0].valid = 1;
    cur->fd_table[fd0].type = FD_PIPE;
    cur->fd_table[fd0].pipe = p;
    cur->fd_table[fd0].pipe_write = 0; // read end
    cur->fd_table[fd0].offset = 0;
    for (int i = fd0+1; i < 16; i++) if (!cur->fd_table[i].valid) { fd1 = i; break; }
    if (fd1 < 0) {
        for (int i = 0; i < 16; i++) if (i != fd0 && !cur->fd_table[i].valid) { fd1 = i; break; }
    }
    if (fd1 < 0 || fd1 == fd0) {
        cur->fd_table[fd0].valid = 0;
        pipe_destroy(p);
        return (uint32_t)-1;
    }
    cur->fd_table[fd1].valid = 1;
    cur->fd_table[fd1].type = FD_PIPE;
    cur->fd_table[fd1].pipe = p;
    cur->fd_table[fd1].pipe_write = 1; // write end
    cur->fd_table[fd1].offset = 0;
    // pipe zaten 1 reader/writer ile oluşturuldu, ref_count=2
    int fds[2] = {fd0, fd1};
    if (copy_to_user(pipefd, fds, 8) != 0) {
        cur->fd_table[fd0].valid = 0;
        cur->fd_table[fd1].valid = 0;
        pipe_destroy(p);
        return (uint32_t)-1;
    }
    return 0;
}

static uint32_t sys_exec(uint32_t path, uint32_t uargs, uint32_t b) {
    (void)b;
    char kpath[FS_MAX_PATH];
    if (copy_user_str(path, kpath, sizeof(kpath)) < 0) return (uint32_t)-1;
    if (lsm_check_path(kpath, LSM_OP_EXEC) != 0) return (uint32_t)-1;
    /* 14E: çalıştırma biti gerekli (root muaf) */
    extern int fs_can_path(const char* path, int req);
    if (fs_can_path(kpath, PERM_X) != 0) return (uint32_t)-1;
    /* 19A: argüman dizesi (0 = yok, en fazla 511 bayt) */
    char kargs[512];
    const char* pargs = 0;
    if (uargs) {
        if (copy_user_str(uargs, kargs, sizeof(kargs)) < 0) return (uint32_t)-1;
        pargs = kargs;
    }
    extern int exec_flat(const char* p, const char* args);
    int ret = exec_flat(kpath, pargs);
    if (ret == 0) {
        /* 3D++++: basarili exec sonrasi rol/tip gecis kurali uygula */
        if (lsm_transition(kpath, LSM_OP_EXEC) == 1) {
            struct task* cur = task_current();
            if (cur) {
                const char* nd = lsm_get_domain();
                int i = 0;
                for (; i < LSM_LABEL_LEN - 1 && nd[i]; i++) cur->lsm_label[i] = nd[i];
                for (; i < LSM_LABEL_LEN; i++) cur->lsm_label[i] = '\0';
            }
        }
    }
    return (uint32_t)ret;
}

static uint32_t sys_nanosleep(uint32_t ticks, uint32_t a, uint32_t b) {
    (void)a; (void)b;
    if (ticks == 0) {
        schedule();
        return 0;
    }
    if (ticks > 10000) ticks = 10000; // cap 100 sec
    uint32_t wake = timer_get_ticks() + ticks;
    sleep_until(wake);
    /* EINTR: sinyal uykuyu erken kesti */
    if (signal_has_pending(task_current())) return (uint32_t)-1;
    return 0;
}

static uint32_t sys_sem_init(uint32_t value, uint32_t b, uint32_t c) {
    (void)b; (void)c;
    extern int sem_create(int v);
    return (uint32_t)sem_create((int)value);
}
static uint32_t sys_sem_wait(uint32_t sem_id, uint32_t b, uint32_t c) {
    (void)b; (void)c;
    extern int sem_wait_id(int id);
    return (uint32_t)sem_wait_id((int)sem_id);
}
static uint32_t sys_sem_post(uint32_t sem_id, uint32_t b, uint32_t c) {
    (void)b; (void)c;
    extern int sem_post_id(int id);
    return (uint32_t)sem_post_id((int)sem_id);
}
static uint32_t sys_sem_destroy(uint32_t sem_id, uint32_t b, uint32_t c) {
    (void)b; (void)c;
    extern int sem_destroy_id(int id);
    return (uint32_t)sem_destroy_id((int)sem_id);
}
static uint32_t sys_nice(uint32_t inc, uint32_t b, uint32_t c) {
    (void)b; (void)c;
    struct task* cur = task_current();
    if (!cur) return (uint32_t)-1;
    int new_prio = cur->priority + (int)inc;
    if (new_prio < 1) new_prio = 1;
    if (new_prio > 3) new_prio = 3;
    cur->priority = new_prio;
    cur->ticks_left = (new_prio + 1) * 5;
    return (uint32_t)new_prio;
}
static uint32_t sys_brk_wrap(uint32_t new_brk, uint32_t b, uint32_t c) {
    (void)b; (void)c;
    extern uint32_t sys_brk(uint32_t nb);
    return sys_brk(new_brk);
}

/* 14E: kimlik + izinler */
static uint32_t sys_getuid_wrap(uint32_t a, uint32_t b, uint32_t c) {
    (void)a; (void)b; (void)c;
    struct task* t = task_current();
    if (!t) return 0;
    return (uint32_t)t->uid;
}

static uint32_t sys_setuid_wrap(uint32_t uid, uint32_t b, uint32_t c) {
    (void)b; (void)c;
    struct task* t = task_current();
    if (!t) return (uint32_t)-1;
    if ((int)uid == t->uid) return (uint32_t)t->uid; /* değişiklik yok */
    /* 22.5: uid değişimi CAP_SETUID gerektirir (uid==0 kontrolü yerine) */
    if (!cap_has(t->caps, CAP_SETUID)) {
        cap_audit(CAP_SETUID, 0);
        return (uint32_t)-1;
    }
    int was_root = (t->uid == 0);
    t->uid = (int)uid;
    if (was_root && t->uid != 0) {
        /* 22.5: root bırakılınca yetkiler düşer (yükselme engeli) */
        cap_drop_all(&t->caps);
    }
    cap_audit(CAP_SETUID, 1);
    return (uint32_t)t->uid;
}

static uint32_t sys_getgid_wrap(uint32_t a, uint32_t b, uint32_t c) {
    (void)a; (void)b; (void)c;
    struct task* t = task_current();
    if (!t) return 0;
    return (uint32_t)t->gid;
}

static uint32_t sys_setgid_wrap(uint32_t gid, uint32_t b, uint32_t c) {
    (void)b; (void)c;
    struct task* t = task_current();
    if (!t) return (uint32_t)-1;
    if ((int)gid == t->gid) return (uint32_t)t->gid; /* değişiklik yok */
    /* 22.5: gid değişimi CAP_SETGID gerektirir */
    if (!cap_has(t->caps, CAP_SETGID)) {
        cap_audit(CAP_SETGID, 0);
        return (uint32_t)-1;
    }
    t->gid = (int)gid;
    cap_audit(CAP_SETGID, 1);
    return (uint32_t)t->gid;
}

/* 20C: ek gruplar (supplementary groups). (buf, size) -> tasarım:
 * size bayt tampon; her gid 4 bayt (int). Dönen: yazılan bayt. */
static uint32_t sys_getgroups_wrap(uint32_t ubuf, uint32_t usize, uint32_t c) {
    (void)c;
    struct task* t = task_current();
    if (!t) return 0;
    if (!ubuf) return (uint32_t)(t->ngroups * 4);
    if (t->ngroups <= 0) return 0;
    uint32_t nbytes = (uint32_t)t->ngroups * 4;
    if (nbytes > usize) nbytes = usize;
    if (nbytes > 128) nbytes = 128;
    if (!is_user_buf_valid(ubuf, nbytes)) return (uint32_t)-1;
    if (copy_to_user(ubuf, (const char*)t->groups, nbytes) != 0) return (uint32_t)-1;
    return nbytes;
}

static uint32_t sys_setgroups_wrap(uint32_t ubuf, uint32_t usize, uint32_t c) {
    (void)c;
    struct task* t = task_current();
    if (!t) return (uint32_t)-1;
    if (!cap_has(t->caps, CAP_SETGID)) return (uint32_t)-1; /* 22.5: sadece yetkili */
    if (!ubuf || usize == 0) {
        t->ngroups = 0;
        return 0;
    }
    if (usize > TASK_NGROUPS * 4) return (uint32_t)-1;
    if (!is_user_buf_valid(ubuf, usize)) return (uint32_t)-1;
    int32_t kg[TASK_NGROUPS];
    if (copy_from_user(ubuf, (char*)kg, usize) != 0) return (uint32_t)-1;
    int cnt = (int)(usize / 4);
    for (int i = 0; i < cnt; i++) t->groups[i] = kg[i];
    t->ngroups = cnt;
    return 0;
}

static uint32_t sys_capget_wrap(uint32_t pid, uint32_t b, uint32_t c) {
    (void)b; (void)c;
    struct task* t = task_current();
    if (!t) return 0;
    if (pid != 0) {
        extern struct task* task_list;
        struct task* k = task_list;
        while (k && k->pid != (int)pid) k = k->next;
        if (!k) return (uint32_t)-1;
        return k->caps;
    }
    return t->caps;
}

static uint32_t sys_capset_wrap(uint32_t caps, uint32_t b, uint32_t c) {
    (void)b; (void)c;
    struct task* t = task_current();
    if (!t) return (uint32_t)-1;
    if (t->uid == 0) {
        /* 22.5: root serbest ama geçersiz bitler reddedilir */
        if ((caps & ~CAP_VALID_MASK) != 0) return (uint32_t)-1;
        t->caps = caps;
        cap_audit(caps, 1);
        return t->caps;
    }
    /* 22.5: yetkisiz yalnızca alt kümeye inebilir (cap.c tek doğruluk kaynağı) */
    uint32_t n = cap_allow_only(t->caps, caps);
    if (n != caps) {
        cap_audit(caps, 0);
        return (uint32_t)-1;
    }
    t->caps = n;
    cap_audit(caps, 1);
    return t->caps;
}

/* 23.5: görev sandbox yönetimi (yalnızca kendi filtresi; geri dönüşsüz sıkılaştırma) */
static uint32_t sys_sb_allow_wrap(uint32_t nr, uint32_t b, uint32_t c) {
    (void)b; (void)c;
    struct task* t = task_current();
    if (!t) return (uint32_t)-1;
    return (uint32_t)sb_allow(t->sb_mask, nr);
}

static uint32_t sys_sb_deny_wrap(uint32_t nr, uint32_t b, uint32_t c) {
    (void)b; (void)c;
    struct task* t = task_current();
    if (!t) return (uint32_t)-1;
    return (uint32_t)sb_deny(t->sb_mask, nr);
}

static uint32_t sys_sb_on_wrap(uint32_t a, uint32_t b, uint32_t c) {
    (void)a; (void)b; (void)c;
    struct task* t = task_current();
    if (!t) return (uint32_t)-1;
    t->sb_on = 1;
    return 0;
}

/* 30.4: kayıtlı ama belgesiz syscall sayacı (0=ABI temiz) */
int syscall_abi_check(void) {
    int missing = 0;
    for (uint32_t i = 0; i < 256; i++) {
        if (syscall_table[i] && !doc_name(i)) missing++;
    }
    return missing;
}

static uint32_t sys_auth_wrap(uint32_t token, uint32_t b, uint32_t c) {
    (void)b; (void)c;
    const char* name = "host"; /* 37.6: basit simülasyon */
    return auth_check(name, token); /* 0 ok / -1 ret */
}

/* 29.4 + 37.4 + 37.7: makine-okunur belgeler + capability denetim günlüğü + audit */
static uint32_t sys_capaudit_wrap(uint32_t idx, uint32_t b, uint32_t c) {
    (void)b; (void)c;
    uint32_t cap, granted;
    struct task* cur = task_current();
    if (!cur) return (uint32_t)-1;
    if (cap_audit_read(idx, &cap, &granted) != 0) return (uint32_t)-1;
    return (uint32_t)(granted ? 1 : 0);
}
static uint32_t sys_docname_wrap(uint32_t nr, uint32_t ubuf, uint32_t max) {
    const char* s = doc_name(nr);
    char kbuf[32];
    int n;
    if (!s) return (uint32_t)-1;
    if (!ubuf || max == 0 || max > sizeof(kbuf)) return (uint32_t)-1;
    if (!is_user_buf_valid(ubuf, max)) return (uint32_t)-1;
    n = doc_copy(s, kbuf, max);
    if (n < 0) return (uint32_t)-1;
    if (copy_to_user(ubuf, kbuf, (uint32_t)n + 1) != 0) return (uint32_t)-1;
    return (uint32_t)n;
}

static uint32_t sys_docdesc_wrap(uint32_t nr, uint32_t ubuf, uint32_t max) {
    const char* s = doc_desc(nr);
    char kbuf[64];
    int n;
    if (!s) return (uint32_t)-1;
    if (!ubuf || max == 0 || max > sizeof(kbuf)) return (uint32_t)-1;
    if (!is_user_buf_valid(ubuf, max)) return (uint32_t)-1;
    n = doc_copy(s, kbuf, max);
    if (n < 0) return (uint32_t)-1;
    if (copy_to_user(ubuf, kbuf, (uint32_t)n + 1) != 0) return (uint32_t)-1;
    return (uint32_t)n;
}

static uint32_t sys_chmod_wrap(uint32_t path, uint32_t mode, uint32_t c) {
    (void)c;
    char kpath[FS_MAX_PATH];
    if (copy_user_str(path, kpath, sizeof(kpath)) < 0) return (uint32_t)-1;
    if (lsm_check_path(kpath, LSM_OP_WRITE) != 0) return (uint32_t)-1;
    extern int fs_chmod(const char* path, int mode);
    return (uint32_t)fs_chmod(kpath, (int)mode);
}

/* 30C: güç geçişi - CAP_SYS_ADMIN gerekir. Dönmez (başarısızsa -1). */
static uint32_t sys_reboot_wrap(uint32_t a, uint32_t b, uint32_t c) {
    (void)a; (void)b; (void)c;
    struct task* t = task_current();
    if (!t || !cap_has(t->caps, CAP_SYS_ADMIN)) return (uint32_t)-1;
    extern void diskfs_sync(void);
    diskfs_sync();
    extern void acpi_reboot(void);
    acpi_reboot(); /* DÖNMEZ */
    return 0;
}

static uint32_t sys_shutdown_wrap(uint32_t a, uint32_t b, uint32_t c) {
    (void)a; (void)b; (void)c;
    struct task* t = task_current();
    if (!t || !cap_has(t->caps, CAP_SYS_ADMIN)) return (uint32_t)-1;
    extern void diskfs_sync(void);
    diskfs_sync();
    extern void acpi_poweroff(void);
    acpi_poweroff(); /* DÖNMEZ */
    return 0;
}

/* 14F: syslog + uptime */
static uint32_t sys_syslog_wrap(uint32_t op, uint32_t buf, uint32_t len) {
    extern int syslog_read(char* b, int m);
    extern int syslog_puts(const char* s);
    if (op == 0) { /* oku + temizle */
        char kbuf[512];
        if (len > sizeof(kbuf) - 1) len = sizeof(kbuf) - 1;
        if (len <= 0) return 0;
        int n = syslog_read(kbuf, (int)len + 1);
        if (n < 0) return (uint32_t)-1;
        if (!is_user_buf_valid(buf, (uint32_t)n)) return (uint32_t)-1;
        if (n > 0 && copy_to_user(buf, kbuf, (uint32_t)n) != 0)
            return (uint32_t)-1;
        return (uint32_t)n;
    } else if (op == 1) { /* yaz */
        char kbuf[512];
        if (len > sizeof(kbuf) - 1) len = sizeof(kbuf) - 1;
        if (len == 0) return 0;
        if (copy_from_user(buf, kbuf, len) != 0) return (uint32_t)-1;
        kbuf[len] = '\0';
        int n = syslog_puts(kbuf);
        return (uint32_t)n;
    }
    return (uint32_t)-1;
}

static uint32_t sys_uptime_wrap(uint32_t a, uint32_t b, uint32_t c) {
    (void)a; (void)b; (void)c;
    return timer_get_ticks() / 100;
}

static uint32_t sys_dup2_wrap(uint32_t oldfd, uint32_t newfd, uint32_t c) {
    (void)c;
    return (uint32_t)fs_dup2((int)oldfd, (int)newfd);
}

static uint32_t sys_futex_wrap(uint32_t uaddr, uint32_t op, uint32_t val) {
    extern int futex_wait(uint32_t u, uint32_t v);
    extern int futex_wake(uint32_t u, int n);
    if (op == 0) { /* FUTEX_WAIT */
        int r = futex_wait(uaddr, val);
        return (uint32_t)r;
    } else if (op == 1) { /* FUTEX_WAKE */
        int r = futex_wake(uaddr, (int)val);
        return (uint32_t)r;
    }
    return (uint32_t)-1;
}

static uint32_t sys_mmap_wrap(uint32_t addr, uint32_t len, uint32_t prot_flags) {
    // prot_flags: low 8 prot, high 8 flags+fd/offset not used for now
    // Simplified: addr=len, prot, flags, fd, offset via extra regs? Use bounce
    // For now, direct call to sys_mmap with addr,len,prot,flags
    extern void* sys_mmap(uint32_t a, uint32_t l, int p, int f, int fd, uint32_t off);
    int prot = prot_flags & 0xFF;
    int flags = (prot_flags >> 8) & 0xFF;
    return (uint32_t)sys_mmap(addr, len, prot, flags, -1, 0);
}
static uint32_t sys_munmap_wrap(uint32_t addr, uint32_t len, uint32_t c) {
    (void)c;
    extern int sys_munmap(uint32_t a, uint32_t l);
    return (uint32_t)sys_munmap(addr, len);
}
/* 13F: thread clone - aynı address space (cr3 paylaşımı), yeni kernel stack */
static uint32_t sys_clone(uint32_t entry, uint32_t stack, uint32_t c) {
    (void)c;
    if (!entry || !stack) return (uint32_t)-1;
    extern struct task* task_clone_thread(uint32_t entry, uint32_t stack);
    struct task* th = task_clone_thread(entry, stack);
    return th ? (uint32_t)th->pid : (uint32_t)-1;
}

static uint32_t sys_signal(uint32_t sig, uint32_t handler, uint32_t c) {
    (void)c;
    extern int sys_signal_handler(int s, uint32_t h);
    return (uint32_t)sys_signal_handler((int)sig, handler);
}
static uint32_t sys_kill(uint32_t pid, uint32_t sig, uint32_t c) {
    (void)c;
    /* 14E: aynı uid ya da root gerekli. task_list walk'u task_lock altında
     * (SMP: başka çekirdek listeden task biçebilir). */
    struct task* cur = task_current();
    if (cur && cur->uid != 0) {
        uint32_t flags;
        int found_uid = -1;
        spin_lock_irqsave(&task_lock, &flags);
        for (struct task* t = task_list; t; t = t->next) {
            if (t->pid == (int)pid) { found_uid = t->uid; break; }
        }
        spin_unlock_irqrestore(&task_lock, flags);
        if (found_uid < 0 || found_uid != cur->uid) return (uint32_t)-1;
    }
    {
        int tgt_uid = 0;
        uint32_t lflags;
        spin_lock_irqsave(&task_lock, &lflags);
        for (struct task* t = task_list; t; t = t->next)
            if (t->pid == (int)pid) { tgt_uid = t->uid; break; }
        spin_unlock_irqrestore(&task_lock, lflags);
        if (lsm_task_kill(tgt_uid, (int)sig) != 0) return (uint32_t)-1;
    }
    extern int sys_kill_handler(int p, int s);
    return (uint32_t)sys_kill_handler((int)pid, (int)sig);
}
static uint32_t sys_sigreturn(uint32_t a, uint32_t b, uint32_t c) {
    (void)a; (void)b; (void)c;
    extern int sys_sigreturn_handler(void);
    return (uint32_t)sys_sigreturn_handler();
}
static uint32_t sys_waitpid(uint32_t pid, uint32_t status, uint32_t options) {
    int st = 0;
    extern int wait_task(int p, int* status);
    extern int wait_task_wnohang(int p, int* status);
    int ret;
    if (options & WNOHANG) ret = wait_task_wnohang((int)pid, &st); /* 19G */
    else ret = wait_task((int)pid, &st);
    if (ret > 0 && status) {
        if (!is_user_buf_valid(status, 4)) return (uint32_t)-1;
        copy_to_user(status, &st, 4);
    }
    return (uint32_t)ret;
}

/* 13G: ham sektör R/W (512B bounce buffer ile) */
static uint32_t sys_blkread(uint32_t lba, uint32_t ubuf, uint32_t c) {
    (void)c;
    extern int blk_read(uint32_t lba, void* buf);
    if (!is_user_buf_valid(ubuf, 512)) return (uint32_t)-1;
    if (blk_read(lba, bounce_buf) != 0) return (uint32_t)-1;
    if (copy_to_user(ubuf, bounce_buf, 512) != 0) return (uint32_t)-1;
    return 0;
}
static uint32_t sys_blkwrite(uint32_t lba, uint32_t ubuf, uint32_t c) {
    (void)c;
    /* 22.5: ham disk yazma CAP_SYS_RAWIO gerektirir */
    struct task* wt = task_current();
    if (!wt || !cap_has(wt->caps, CAP_SYS_RAWIO)) {
        cap_audit(CAP_SYS_RAWIO, 0);
        return (uint32_t)-1;
    }
    extern int blk_write(uint32_t lba, const void* buf);
    if (!is_user_buf_valid(ubuf, 512)) return (uint32_t)-1;
    if (copy_from_user(ubuf, bounce_buf, 512) != 0) return (uint32_t)-1;
    if (blk_write(lba, bounce_buf) != 0) return (uint32_t)-1;
    return 0;
}
static uint32_t sys_blkinfo(uint32_t a, uint32_t b, uint32_t c) {
    (void)a; (void)b; (void)c;
    extern uint32_t blk_capacity(void);
    return blk_capacity();
}
/* 18A: input hub'dan bir olay al (6 byte struct). 1 olay / 0 boş. */
static uint32_t sys_input(uint32_t uev, uint32_t b, uint32_t c) {
    (void)b; (void)c;
    extern int input_pop(struct input_event* ev);
    if (!is_user_buf_valid(uev, 6)) return (uint32_t)-1;
    struct input_event kev;
    int r = input_pop(&kev);
    if (r <= 0) return 0;
    if (copy_to_user(uev, &kev, 6) != 0) return (uint32_t)-1;
    return 1;
}
/* 18B: fb modunu al (12 byte {w,h,bpp}). 1 aktif / 0 yok. */
static uint32_t sys_fbinfo(uint32_t umode, uint32_t b, uint32_t c) {
    (void)b; (void)c;
    extern int fb_active(void);
    extern void fb_get_mode(uint32_t* w, uint32_t* h, uint32_t* bpp);
    if (!is_user_buf_valid(umode, 12)) return (uint32_t)-1;
    uint32_t m[3] = {0, 0, 0};
    if (fb_active()) fb_get_mode(&m[0], &m[1], &m[2]);
    else return 0;
    if (copy_to_user(umode, m, 12) != 0) return (uint32_t)-1;
    return 1;
}
/* 13H: diskfs dosya yaz/oku (isim + data bounce buffer ile) */
static uint32_t sys_dfsave(uint32_t uname, uint32_t ubuf, uint32_t len) {
    extern int dfile_write(const char* name, const char* data, int len);
    if (!uname || !paging_get_phys(uname)) return (uint32_t)-1;
    if (len > DISKFS_MAXFILE) return (uint32_t)-1;
    if (len > 0 && !is_user_buf_valid_big(ubuf, len)) return (uint32_t)-1;
    char kname[25];
    if (copy_user_str(uname, kname, sizeof(kname)) < 0) return (uint32_t)-1;
    if (lsm_check_path(kname, LSM_OP_WRITE) != 0) return (uint32_t)-1;
    if (len > 0 && copy_from_user(ubuf, bounce_buf, len) != 0) return (uint32_t)-1;
    return (uint32_t)dfile_write(kname, (const char*)bounce_buf, (int)len);
}
static uint32_t sys_dfload(uint32_t uname, uint32_t ubuf, uint32_t maxlen) {
    extern int dfile_read(const char* name, char* buf, int maxlen);
    if (!uname || !paging_get_phys(uname)) return (uint32_t)-1;
    if (maxlen > DISKFS_MAXFILE) maxlen = DISKFS_MAXFILE; /* 17B: büyük okuma */
    if (maxlen > 0 && !is_user_buf_valid_big(ubuf, maxlen)) return (uint32_t)-1;
    char kname[25];
    if (copy_user_str(uname, kname, sizeof(kname)) < 0) return (uint32_t)-1;
    if (lsm_check_path(kname, LSM_OP_READ) != 0) return (uint32_t)-1;
    int n = dfile_read(kname, (char*)bounce_buf, (int)maxlen);
    if (n < 0) return (uint32_t)-1;
    if (n > 0 && copy_to_user(ubuf, bounce_buf, (uint32_t)n) != 0) return (uint32_t)-1;
    return (uint32_t)n;
}

/* 17 serisi: diskfs v2 syscall'ları */
static uint32_t sys_dfmkdir(uint32_t uname, uint32_t b, uint32_t c) {
    (void)b; (void)c;
    extern int df_mkdir(const char* path);
    char kname[25];
    if (df_copy_path(uname, kname) < 0) return (uint32_t)-1;
    if (lsm_check_path(kname, LSM_OP_CREATE) != 0) return (uint32_t)-1;
    return (uint32_t)df_mkdir(kname);
}
static uint32_t sys_dfremove(uint32_t uname, uint32_t b, uint32_t c) {
    (void)b; (void)c;
    extern int df_remove(const char* path);
    char kname[25];
    if (df_copy_path(uname, kname) < 0) return (uint32_t)-1;
    if (lsm_check_path(kname, LSM_OP_DELETE) != 0) return (uint32_t)-1;
    return (uint32_t)df_remove(kname);
}
static uint32_t sys_dftruncate(uint32_t uname, uint32_t b, uint32_t c) {
    (void)b; (void)c;
    extern int df_truncate(const char* path);
    char kname[25];
    if (df_copy_path(uname, kname) < 0) return (uint32_t)-1;
    if (lsm_check_path(kname, LSM_OP_WRITE) != 0) return (uint32_t)-1;
    return (uint32_t)df_truncate(kname);
}
static uint32_t sys_dfstat(uint32_t uname, uint32_t b, uint32_t c) {
    (void)b; (void)c;
    extern int df_stat(const char* path, struct dfs_stat* out);
    char kname[25];
    struct dfs_stat st;
    if (df_copy_path(uname, kname) < 0) return (uint32_t)-1;
    if (df_stat(kname, &st) != 0) return (uint32_t)-1;
    if (st.size > 0x7FFFFFFFu) return (uint32_t)-1;
    return (st.is_dir ? 0x80000000u : 0u) | st.size;
}
static uint32_t sys_dflist(uint32_t uname, uint32_t ubuf, uint32_t maxlen) {
    extern int df_readdir(const char* path, char* out, int max);
    char kname[25];
    if (df_copy_path(uname, kname) < 0) return (uint32_t)-1;
    if (maxlen == 0 || maxlen > 4096) return (uint32_t)-1;
    if (!is_user_buf_valid(ubuf, maxlen)) return (uint32_t)-1;
    int n = df_readdir(kname, (char*)bounce_buf, (int)maxlen);
    if (n < 0) return (uint32_t)-1;
    if (n > 0 && copy_to_user(ubuf, bounce_buf, (uint32_t)n) != 0) return (uint32_t)-1;
    return (uint32_t)n;
}
static uint32_t sys_dfcheck(uint32_t a, uint32_t b, uint32_t c) {
    (void)a; (void)b; (void)c;
    extern int df_check(void);
    return (uint32_t)df_check();
}
/* 19J: chfs listeleme — "ad\n" (dizinse "ad/\n") satırları. chfs flat
 * olduğundan path yok sayılır, filtreleme kullanıcıda yapılır. */
static uint32_t sys_lsdir(uint32_t uname, uint32_t ubuf, uint32_t maxlen) {
    extern int chfs_list_dir(const char* path, struct fs_list_entry* out, int max);
    char kname[FS_MAX_PATH];
    static struct fs_list_entry kents[FS_LIST_MAX];
    if (copy_user_str(uname, kname, sizeof(kname)) < 0) return (uint32_t)-1;
    if (maxlen == 0 || maxlen > 4096) return (uint32_t)-1;
    if (!is_user_buf_valid(ubuf, maxlen)) return (uint32_t)-1;
    int n = chfs_list_dir(kname, kents, FS_LIST_MAX);
    if (n < 0) return (uint32_t)-1;
    uint32_t pos = 0;
    for (int i = 0; i < n; i++) {
        const char* nm = kents[i].name;
        int bl = 0;
        while (nm[bl] && bl < FS_LIST_NAME_LEN - 1) bl++;
        if (pos + (uint32_t)bl + 2 > maxlen) break;
        if (pos + (uint32_t)bl + 2 > BOUNCE_SIZE) break;
        for (int k = 0; k < bl; k++) bounce_buf[pos++] = (uint8_t)nm[k];
        if (kents[i].is_dir) bounce_buf[pos++] = '/';
        bounce_buf[pos++] = '\n';
    }
    if (pos > 0 && copy_to_user(ubuf, bounce_buf, pos) != 0) return (uint32_t)-1;
    return pos;
}

/* 19K: Sanal terminal değiştir (1=GUI, 2..4=metin konsolu). */
static uint32_t sys_vtswitch(uint32_t vt, uint32_t b, uint32_t c) {
    (void)b; (void)c;
    if (vt < VT_MIN || vt > VT_MAX) return (uint32_t)-1;
    serial_puts("[VTSWITCH] pid="); serial_puthex(task_current()->pid);
    serial_puts(" -> "); serial_putc((char)('0' + vt)); serial_puts("\n");
    return (uint32_t)vt_switch((int)vt);
}

/* 15C: per-task TLS tabanı — clone/fork taşır (fork.c/clone.c). */
static uint32_t sys_tls_get(uint32_t a, uint32_t b, uint32_t c) {
    (void)a; (void)b; (void)c;
    struct task* cur = task_current();
    return cur ? cur->user_tls : 0;
}

static uint32_t sys_tls_set(uint32_t addr, uint32_t b, uint32_t c) {
    (void)b; (void)c;
    struct task* cur = task_current();
    if (!cur) return (uint32_t)-1;
    uint32_t old = cur->user_tls;
    cur->user_tls = addr;
    return old;
}


/* ============================================================
 * 1.2/1.3: VFS syscall arayüzü (vfs_core + diskfs/chfs adaptörleri)
 * 5.2: Soket syscall'ları (kernel/net/socket.c + fd tablosu)
 * ============================================================ */
#define VFS_SFD_BASE 32
#define VFS_SFD_MAX  32
static struct vfs_file* vfs_sfd_tab[VFS_SFD_MAX];

static struct vfs_cred sys_cred(void) {
    struct vfs_cred c;
    struct task* t = task_current();
    c.uid = t ? (uint32_t)t->uid : 0;
    c.gid = t ? (uint32_t)t->gid : 0;
    return c;
}

static int vfs_sfd_alloc(struct vfs_file* f) {
    for (int i = 0; i < VFS_SFD_MAX; i++) {
        if (!vfs_sfd_tab[i]) { vfs_sfd_tab[i] = f; return VFS_SFD_BASE + i; }
    }
    return -1;
}

static struct vfs_file* vfs_sfd_get(int fd) {
    int i = fd - VFS_SFD_BASE;
    if (i < 0 || i >= VFS_SFD_MAX) return 0;
    return vfs_sfd_tab[i];
}

static uint32_t sys_vopen(uint32_t upath, uint32_t flags, uint32_t c) {
    (void)c;
    char kpath[VFS_PATH_MAX];
    if (copy_user_str(upath, kpath, sizeof(kpath)) < 0) return (uint32_t)-1;
    if (lsm_file_open(kpath, (int)flags) != 0) return (uint32_t)-1;
    struct vfs_file* f = 0;
    if (vfs_open(kpath, (int)flags, sys_cred(), &f) != 0 || !f) return (uint32_t)-1;
    int fd = vfs_sfd_alloc(f);
    if (fd < 0) { vfs_close(f); return (uint32_t)-1; }
    return (uint32_t)fd;
}

static uint32_t sys_vread(uint32_t fd, uint32_t ubuf, uint32_t len) {
    struct vfs_file* f = vfs_sfd_get((int)fd);
    if (!f) return (uint32_t)-1;
    if (len > BOUNCE_SIZE) len = BOUNCE_SIZE;
    if (len > 0 && !is_user_buf_valid_big(ubuf, len)) return (uint32_t)-1;
    int n = vfs_read(f, bounce_buf, len);
    if (n < 0) return (uint32_t)-1;
    if (n > 0 && copy_to_user(ubuf, bounce_buf, (uint32_t)n) != 0) return (uint32_t)-1;
    return (uint32_t)n;
}

static uint32_t sys_vwrite(uint32_t fd, uint32_t ubuf, uint32_t len) {
    struct vfs_file* f = vfs_sfd_get((int)fd);
    if (!f) return (uint32_t)-1;
    if (len > BOUNCE_SIZE) len = BOUNCE_SIZE;
    if (len > 0 && copy_from_user(ubuf, bounce_buf, len) != 0) return (uint32_t)-1;
    int n = vfs_write(f, bounce_buf, len);
    if (n < 0) return (uint32_t)-1;
    return (uint32_t)n;
}

static uint32_t sys_vclose(uint32_t fd, uint32_t a, uint32_t b) {
    (void)a; (void)b;
    int i = (int)fd - VFS_SFD_BASE;
    if (i < 0 || i >= VFS_SFD_MAX || !vfs_sfd_tab[i]) return (uint32_t)-1;
    vfs_close(vfs_sfd_tab[i]);
    vfs_sfd_tab[i] = 0;
    return 0;
}

static uint32_t sys_vmkdir(uint32_t upath, uint32_t mode, uint32_t c) {
    (void)c;
    char kpath[VFS_PATH_MAX];
    if (copy_user_str(upath, kpath, sizeof(kpath)) < 0) return (uint32_t)-1;
    if (lsm_check_path(kpath, LSM_OP_CREATE) != 0) return (uint32_t)-1;
    return (uint32_t)vfs_mkdir(kpath, mode, sys_cred());
}

static uint32_t sys_vunlink(uint32_t upath, uint32_t a, uint32_t b) {
    (void)a; (void)b;
    char kpath[VFS_PATH_MAX];
    if (copy_user_str(upath, kpath, sizeof(kpath)) < 0) return (uint32_t)-1;
    if (lsm_check_path(kpath, LSM_OP_DELETE) != 0) return (uint32_t)-1;
    return (uint32_t)vfs_unlink(kpath, sys_cred());
}

static uint32_t sys_vrmdir(uint32_t upath, uint32_t a, uint32_t b) {
    (void)a; (void)b;
    char kpath[VFS_PATH_MAX];
    if (copy_user_str(upath, kpath, sizeof(kpath)) < 0) return (uint32_t)-1;
    if (lsm_check_path(kpath, LSM_OP_DELETE) != 0) return (uint32_t)-1;
    return (uint32_t)vfs_rmdir(kpath, sys_cred());
}

static uint32_t sys_vlist(uint32_t upath, uint32_t ubuf, uint32_t maxlen) {
    char kpath[VFS_PATH_MAX];
    if (copy_user_str(upath, kpath, sizeof(kpath)) < 0) return (uint32_t)-1;
    if (maxlen == 0 || maxlen > 4096) return (uint32_t)-1;
    if (!is_user_buf_valid_big(ubuf, maxlen)) return (uint32_t)-1;
    uint32_t pos = 0;
    char nm[VFS_NAME_MAX + 1];
    int type;
    for (uint32_t idx = 0; idx < 256; idx++) {
        if (vfs_readdir(kpath, idx, nm, &type, sys_cred()) != 0) break;
        int bl = 0;
        while (nm[bl] && bl < VFS_NAME_MAX) bl++;
        if (pos + (uint32_t)bl + 2 > maxlen) break;
        for (int k = 0; k < bl; k++) bounce_buf[pos++] = (uint8_t)nm[k];
        if (type == VFS_DT_DIR) bounce_buf[pos++] = '/';
        bounce_buf[pos++] = '\n';
    }
    if (pos > 0 && copy_to_user(ubuf, bounce_buf, pos) != 0) return (uint32_t)-1;
    return pos;
}

static uint32_t sys_vstat(uint32_t upath, uint32_t uout, uint32_t c) {
    (void)c;
    char kpath[VFS_PATH_MAX];
    if (copy_user_str(upath, kpath, sizeof(kpath)) < 0) return (uint32_t)-1;
    if (!is_user_buf_valid(uout, 20)) return (uint32_t)-1;
    struct vfs_inode* ino = 0;
    if (vfs_resolve(kpath, sys_cred(), &ino) != 0 || !ino) return (uint32_t)-1;
    uint32_t out[5];
    out[0] = ino->mode;
    out[1] = ino->size;
    out[2] = ino->ino;
    out[3] = ino->uid;
    out[4] = ino->gid;
    vfs_inode_put(ino);
    if (copy_to_user(uout, out, 20) != 0) return (uint32_t)-1;
    return 0;
}

/* 1.4: VFS ACL syscall'lari (path tabanli; owner/root set edebilir) */
static uint32_t sys_vacl_set(uint32_t upath, uint32_t uentries, uint32_t count) {
    char kpath[VFS_PATH_MAX];
    if (copy_user_str(upath, kpath, sizeof(kpath)) < 0) return (uint32_t)-1;
    if (lsm_check_path(kpath, LSM_OP_WRITE) != 0) return (uint32_t)-1;
    if (count > VFS_ACL_MAX) return (uint32_t)-1;
    struct vfs_acl_entry ents[VFS_ACL_MAX];
    if (count > 0) {
        if (!uentries) return (uint32_t)-1;
        if (copy_from_user(uentries, ents, count * (uint32_t)sizeof(ents[0])) != 0)
            return (uint32_t)-1;
    }
    struct vfs_inode* ino = 0;
    struct vfs_cred cred = sys_cred();
    if (vfs_resolve(kpath, cred, &ino) != 0 || !ino) return (uint32_t)-1;
    if (cred.uid != 0 && cred.uid != ino->uid) {
        vfs_inode_put(ino);
        return (uint32_t)-1;
    }
    int r = vfs_acl_set(ino, count ? ents : 0, (int)count);
    vfs_inode_put(ino);
    return r == 0 ? 0 : (uint32_t)-1;
}

static uint32_t sys_vacl_get(uint32_t upath, uint32_t uout, uint32_t max_entries) {
    char kpath[VFS_PATH_MAX];
    if (copy_user_str(upath, kpath, sizeof(kpath)) < 0) return (uint32_t)-1;
    if (lsm_check_path(kpath, LSM_OP_READ) != 0) return (uint32_t)-1;
    struct vfs_inode* ino = 0;
    struct vfs_cred cred = sys_cred();
    if (vfs_resolve(kpath, cred, &ino) != 0 || !ino) return (uint32_t)-1;
    if (cred.uid != 0 && cred.uid != ino->uid && vfs_can(ino, cred, VFS_R) != 0) {
        vfs_inode_put(ino);
        return (uint32_t)-1;
    }
    if (!uout || max_entries == 0) {
        uint32_t n = ino->acl_count;
        vfs_inode_put(ino);
        return n;
    }
    if (max_entries > VFS_ACL_MAX) max_entries = VFS_ACL_MAX;
    struct vfs_acl_entry ents[VFS_ACL_MAX];
    int n = vfs_acl_get(ino, ents, (int)max_entries);
    vfs_inode_put(ino);
    if (n < 0) return (uint32_t)-1;
    if (n > 0 && copy_to_user(uout, ents, (uint32_t)n * (uint32_t)sizeof(ents[0])) != 0)
        return (uint32_t)-1;
    return (uint32_t)n;
}

/* 1.4c: VFS xattr + default ACL syscall'lari */
static uint32_t sys_vxattr_set(uint32_t upath, uint32_t uname, uint32_t uarg) {
    char kpath[VFS_PATH_MAX], name[64];
    if (copy_user_str(upath, kpath, sizeof(kpath)) < 0) return (uint32_t)-1;
    if (copy_user_str(uname, name, sizeof(name)) < 0) return (uint32_t)-1;
    if (lsm_check_path(kpath, LSM_OP_WRITE) != 0) return (uint32_t)-1;
    if (!uarg || !is_user_buf_valid(uarg, 8)) return (uint32_t)-1;
    uint32_t a[2];
    if (copy_from_user(uarg, a, 8) != 0) return (uint32_t)-1;
    if (a[1] > VFS_XATTR_VALUE_MAX) return (uint32_t)-1;
    uint8_t val[VFS_XATTR_VALUE_MAX];
    if (a[1] > 0) {
        if (!a[0] || !is_user_buf_valid(a[0], a[1])) return (uint32_t)-1;
        if (copy_from_user(a[0], val, a[1]) != 0) return (uint32_t)-1;
    }
    struct vfs_cred cred = sys_cred();
    struct vfs_inode* ino = 0;
    if (vfs_resolve(kpath, cred, &ino) != 0 || !ino) return (uint32_t)-1;
    if (cred.uid != 0 && cred.uid != ino->uid) { vfs_inode_put(ino); return (uint32_t)-1; }
    int r = vfs_xattr_set(ino, name, a[1] ? val : 0, a[1]);
    vfs_inode_put(ino);
    return r == 0 ? 0 : (uint32_t)-1;
}
static uint32_t sys_vxattr_get(uint32_t upath, uint32_t uname, uint32_t uarg) {
    char kpath[VFS_PATH_MAX], name[64];
    if (copy_user_str(upath, kpath, sizeof(kpath)) < 0) return (uint32_t)-1;
    if (copy_user_str(uname, name, sizeof(name)) < 0) return (uint32_t)-1;
    if (lsm_check_path(kpath, LSM_OP_READ) != 0) return (uint32_t)-1;
    if (!uarg || !is_user_buf_valid(uarg, 8)) return (uint32_t)-1;
    uint32_t a[2];
    if (copy_from_user(uarg, a, 8) != 0) return (uint32_t)-1;
    if (a[1] > VFS_XATTR_VALUE_MAX) a[1] = VFS_XATTR_VALUE_MAX;
    struct vfs_cred cred = sys_cred();
    struct vfs_inode* ino = 0;
    if (vfs_resolve(kpath, cred, &ino) != 0 || !ino) return (uint32_t)-1;
    uint8_t val[VFS_XATTR_VALUE_MAX];
    uint32_t len = (a[0] && a[1]) ? a[1] : 0;
    int r = vfs_xattr_get(ino, name, a[0] ? val : 0, &len);
    vfs_inode_put(ino);
    if (r != 0) return (uint32_t)-1;
    if (a[0] && a[1]) {
        if (len > a[1] || !is_user_buf_valid(a[0], len)) return (uint32_t)-1;
        if (copy_to_user(a[0], val, len) != 0) return (uint32_t)-1;
    }
    return len;
}
static uint32_t sys_vxattr_list(uint32_t upath, uint32_t uout, uint32_t max) {
    char kpath[VFS_PATH_MAX];
    if (copy_user_str(upath, kpath, sizeof(kpath)) < 0) return (uint32_t)-1;
    if (lsm_check_path(kpath, LSM_OP_READ) != 0) return (uint32_t)-1;
    if (max > 512) max = 512;
    if (max > 0 && (!uout || !is_user_buf_valid(uout, max))) return (uint32_t)-1;
    struct vfs_inode* ino = 0;
    if (vfs_resolve(kpath, sys_cred(), &ino) != 0 || !ino) return (uint32_t)-1;
    char buf[512];
    int n = vfs_xattr_list(ino, uout ? buf : 0, (int)max);
    vfs_inode_put(ino);
    if (n < 0) return (uint32_t)-1;
    if (uout && n > 0 && copy_to_user(uout, buf, (uint32_t)n) != 0) return (uint32_t)-1;
    return (uint32_t)n;
}
static uint32_t sys_vxattr_remove(uint32_t upath, uint32_t uname, uint32_t c) {
    (void)c;
    char kpath[VFS_PATH_MAX], name[64];
    if (copy_user_str(upath, kpath, sizeof(kpath)) < 0) return (uint32_t)-1;
    if (copy_user_str(uname, name, sizeof(name)) < 0) return (uint32_t)-1;
    if (lsm_check_path(kpath, LSM_OP_WRITE) != 0) return (uint32_t)-1;
    struct vfs_cred cred = sys_cred();
    struct vfs_inode* ino = 0;
    if (vfs_resolve(kpath, cred, &ino) != 0 || !ino) return (uint32_t)-1;
    if (cred.uid != 0 && cred.uid != ino->uid) { vfs_inode_put(ino); return (uint32_t)-1; }
    int r = vfs_xattr_remove(ino, name);
    vfs_inode_put(ino);
    return r == 0 ? 0 : (uint32_t)-1;
}
static uint32_t sys_vacl_def_set(uint32_t upath, uint32_t uentries, uint32_t count) {
    char kpath[VFS_PATH_MAX];
    if (copy_user_str(upath, kpath, sizeof(kpath)) < 0) return (uint32_t)-1;
    if (lsm_check_path(kpath, LSM_OP_WRITE) != 0) return (uint32_t)-1;
    if (count > VFS_ACL_MAX) return (uint32_t)-1;
    struct vfs_acl_entry ents[VFS_ACL_MAX];
    if (count > 0) {
        if (!uentries || !is_user_buf_valid(uentries, count * (uint32_t)sizeof(ents[0])))
            return (uint32_t)-1;
        if (copy_from_user(uentries, ents, count * (uint32_t)sizeof(ents[0])) != 0)
            return (uint32_t)-1;
    }
    struct vfs_cred cred = sys_cred();
    struct vfs_inode* ino = 0;
    if (vfs_resolve(kpath, cred, &ino) != 0 || !ino) return (uint32_t)-1;
    if (cred.uid != 0 && cred.uid != ino->uid) { vfs_inode_put(ino); return (uint32_t)-1; }
    int r = vfs_default_acl_set(ino, count ? ents : 0, (int)count);
    vfs_inode_put(ino);
    return r == 0 ? 0 : (uint32_t)-1;
}
static uint32_t sys_vacl_def_get(uint32_t upath, uint32_t uout, uint32_t max_entries) {
    char kpath[VFS_PATH_MAX];
    if (copy_user_str(upath, kpath, sizeof(kpath)) < 0) return (uint32_t)-1;
    if (lsm_check_path(kpath, LSM_OP_READ) != 0) return (uint32_t)-1;
    struct vfs_cred cred = sys_cred();
    struct vfs_inode* ino = 0;
    if (vfs_resolve(kpath, cred, &ino) != 0 || !ino) return (uint32_t)-1;
    if (cred.uid != 0 && cred.uid != ino->uid && vfs_can(ino, cred, VFS_R) != 0) {
        vfs_inode_put(ino); return (uint32_t)-1;
    }
    if (!uout || max_entries == 0) {
        uint32_t n = ino->acl_default_count;
        vfs_inode_put(ino); return n;
    }
    if (max_entries > VFS_ACL_MAX) max_entries = VFS_ACL_MAX;
    struct vfs_acl_entry ents[VFS_ACL_MAX];
    int n = vfs_default_acl_get(ino, ents, (int)max_entries);
    vfs_inode_put(ino);
    if (n < 0) return (uint32_t)-1;
    if (n > 0 && copy_to_user(uout, ents, (uint32_t)n * (uint32_t)sizeof(ents[0])) != 0)
        return (uint32_t)-1;
    return (uint32_t)n;
}

static uint32_t sys_vmount(uint32_t upath, uint32_t fstype, uint32_t c) {
    (void)c;
    char kpath[VFS_PATH_MAX];
    if (copy_user_str(upath, kpath, sizeof(kpath)) < 0) return (uint32_t)-1;
    if (lsm_check_path(kpath, LSM_OP_MOUNT) != 0) return (uint32_t)-1;
    struct vfs_sb* sb = 0;
    if (fstype == 0) sb = chfs_vfs_sb();
    else if (fstype == 1) sb = diskfs_vfs_sb();
    if (!sb) return (uint32_t)-1;
    return (uint32_t)vfs_mount(kpath, sb);
}

static uint32_t sys_vumount(uint32_t upath, uint32_t a, uint32_t b) {
    (void)a; (void)b;
    char kpath[VFS_PATH_MAX];
    if (copy_user_str(upath, kpath, sizeof(kpath)) < 0) return (uint32_t)-1;
    if (lsm_check_path(kpath, LSM_OP_MOUNT) != 0) return (uint32_t)-1;
    return (uint32_t)vfs_umount(kpath);
}

static uint32_t sys_mntns_unshare(uint32_t a, uint32_t b, uint32_t c) {
    (void)a; (void)b; (void)c;
    struct task* t = task_current();
    if (!t) return (uint32_t)-1;
    int id = vfs_ns_clone(t->mnt_ns);
    if (id < 0) return (uint32_t)-1;
    t->mnt_ns = id;
    vfs_ns_switch(id);
    return (uint32_t)id;
}

/* --- 5.2 soket syscall'ları --- */
static int sock_fd_alloc(struct task* t, int sid) {
    if (!t) return -1;
    for (int i = 0; i < 16; i++) {
        if (!t->fd_table[i].valid) {
            memset(&t->fd_table[i], 0, sizeof(t->fd_table[i]));
            t->fd_table[i].valid = 1;
            t->fd_table[i].type = FD_SOCKET;
            t->fd_table[i].sock_id = sid;
            return i;
        }
    }
    return -1;
}

static int sock_fd_sid(uint32_t fd) {
    struct task* t = task_current();
    if (!t || fd >= 16 || !t->fd_table[fd].valid ||
        t->fd_table[fd].type != FD_SOCKET) return -1;
    return t->fd_table[fd].sock_id;
}

static uint32_t sys_socket(uint32_t domain, uint32_t type, uint32_t proto) {
    int sid = sock_socket((int)domain, (int)type, (int)proto);
    if (sid < 0) return (uint32_t)-1;
    int fd = sock_fd_alloc(task_current(), sid);
    if (fd < 0) { sock_close(sid); return (uint32_t)-1; }
    return (uint32_t)fd;
}

static uint32_t sys_bind(uint32_t fd, uint32_t port, uint32_t ip) {
    int sid = sock_fd_sid(fd);
    if (sid < 0) return (uint32_t)-1;
    return (uint32_t)sock_bind(sid, ip, (uint16_t)port);
}

static uint32_t sys_listen(uint32_t fd, uint32_t backlog, uint32_t c) {
    (void)c;
    int sid = sock_fd_sid(fd);
    if (sid < 0) return (uint32_t)-1;
    return (uint32_t)sock_listen(sid, (int)backlog);
}

static uint32_t sys_accept(uint32_t fd, uint32_t a, uint32_t b) {
    (void)a; (void)b;
    int sid = sock_fd_sid(fd);
    if (sid < 0) return (uint32_t)-1;
    int newsid = sock_accept(sid);
    if (newsid < 0) return (uint32_t)-1;
    int nfd = sock_fd_alloc(task_current(), newsid);
    if (nfd < 0) { sock_close(newsid); return (uint32_t)-1; }
    return (uint32_t)nfd;
}

static uint32_t sys_connect(uint32_t fd, uint32_t ip, uint32_t port) {
    int sid = sock_fd_sid(fd);
    if (sid < 0) return (uint32_t)-1;
    int nb = sock_is_nonblock(sid);
    if (sock_connect(sid, ip, (uint16_t)port) != 0) return (uint32_t)-1;
    if (sock_state(sid) == SOCK_STATE_CONNECTING) {
        /* 5.2e: nonblocking connect hemen EINPROGRESS dondurur; blocking
         * mod (varsayilan) ESTABLISHED/CLOSED/bitis/sinyale kadar bekler. */
        if (nb) return (uint32_t)SOCK_EINPROGRESS;
        uint32_t deadline = timer_get_ticks() + 300;
        while (sock_state(sid) == SOCK_STATE_CONNECTING) {
            if (signal_has_pending(task_current())) return (uint32_t)-1;
            if ((int32_t)(timer_get_ticks() - deadline) >= 0) return (uint32_t)-1;
            task_yield();
        }
        if (sock_state(sid) != SOCK_STATE_ESTABLISHED) return (uint32_t)-1;
    }
    return 0;
}

static uint32_t sys_send(uint32_t fd, uint32_t ubuf, uint32_t len) {
    int sid = sock_fd_sid(fd);
    if (sid < 0) return (uint32_t)-1;
    if (len > BOUNCE_SIZE) len = BOUNCE_SIZE;
    if (len == 0) return 0;
    if (copy_from_user(ubuf, bounce_buf, len) != 0) return (uint32_t)-1;
    return (uint32_t)sock_send(sid, (const char*)bounce_buf, (int)len);
}

static uint32_t sys_recv(uint32_t fd, uint32_t ubuf, uint32_t len) {
    int sid = sock_fd_sid(fd);
    if (sid < 0) return (uint32_t)-1;
    if (len > BOUNCE_SIZE) len = BOUNCE_SIZE;
    if (len == 0) return 0;
    if (!is_user_buf_valid_big(ubuf, len)) return (uint32_t)-1;
    int nb = sock_is_nonblock(sid);
    if (nb) {
        /* 5.2e: nonblocking recv — veri/EOF yoksa EAGAIN */
        int rev = sock_poll(sid, SOCK_POLLIN);
        if (rev < 0) return (uint32_t)-1;
        if (!(rev & (SOCK_POLLIN | SOCK_POLLHUP | SOCK_POLLERR)))
            return (uint32_t)SOCK_EAGAIN;
    } else {
        /* blocking recv: hazir olana / kapanana / sinyal veya timeout'a kadar bekle */
        uint32_t deadline = timer_get_ticks() + 500;
        for (;;) {
            int rev = sock_poll(sid, SOCK_POLLIN);
            if (rev < 0) return (uint32_t)-1;
            if (rev & (SOCK_POLLIN | SOCK_POLLHUP | SOCK_POLLERR)) break;
            if (sock_state(sid) == SOCK_STATE_CLOSED) break;
            if (signal_has_pending(task_current())) return (uint32_t)-1;
            if ((int32_t)(timer_get_ticks() - deadline) >= 0) return (uint32_t)-1;
            task_yield();
        }
    }
    int n = sock_recv(sid, bounce_buf, (int)len);
    if (n < 0) return (uint32_t)-1;
    if (n > 0 && copy_to_user(ubuf, bounce_buf, (uint32_t)n) != 0) return (uint32_t)-1;
    return (uint32_t)n;
}

/* 5.2f: UDP sendto/recvfrom — 3 arg syscall icin kullanici struct'i */
struct k_sockto_args { uint32_t len; uint32_t ip; uint32_t port; };

static uint32_t sys_sendto(uint32_t fd, uint32_t ubuf, uint32_t uargs) {
    int sid = sock_fd_sid(fd);
    if (sid < 0 || !uargs) return (uint32_t)-1;
    struct k_sockto_args ka;
    if (copy_from_user(uargs, &ka, sizeof(ka)) != 0) return (uint32_t)-1;
    if (ka.len == 0 || ka.len > BOUNCE_SIZE) return (uint32_t)-1;
    if (!is_user_buf_valid_big(ubuf, ka.len)) return (uint32_t)-1;
    if (copy_from_user(ubuf, bounce_buf, ka.len) != 0) return (uint32_t)-1;
    int n = sock_sendto(sid, bounce_buf, (int)ka.len, ka.ip, (uint16_t)ka.port);
    return n < 0 ? (uint32_t)-1 : (uint32_t)n;
}

static uint32_t sys_recvfrom(uint32_t fd, uint32_t ubuf, uint32_t uargs) {
    int sid = sock_fd_sid(fd);
    if (sid < 0 || !uargs) return (uint32_t)-1;
    struct k_sockto_args ka;
    if (copy_from_user(uargs, &ka, sizeof(ka)) != 0) return (uint32_t)-1;
    uint32_t len = ka.len;
    if (len > BOUNCE_SIZE) len = BOUNCE_SIZE;
    if (len == 0) return 0;
    if (!is_user_buf_valid_big(ubuf, len)) return (uint32_t)-1;
    int nb = sock_is_nonblock(sid);
    if (nb) {
        int rev = sock_poll(sid, SOCK_POLLIN);
        if (rev < 0) return (uint32_t)-1;
        if (!(rev & (SOCK_POLLIN | SOCK_POLLHUP | SOCK_POLLERR)))
            return (uint32_t)SOCK_EAGAIN;
    } else {
        uint32_t deadline = timer_get_ticks() + 500;
        for (;;) {
            int rev = sock_poll(sid, SOCK_POLLIN);
            if (rev < 0) return (uint32_t)-1;
            if (rev & (SOCK_POLLIN | SOCK_POLLHUP | SOCK_POLLERR)) break;
            if (sock_state(sid) == SOCK_STATE_CLOSED) break;
            if (signal_has_pending(task_current())) return (uint32_t)-1;
            if ((int32_t)(timer_get_ticks() - deadline) >= 0) return (uint32_t)-1;
            task_yield();
        }
    }
    uint32_t sip = 0; uint16_t sport = 0;
    int n = sock_recvfrom(sid, bounce_buf, (int)len, &sip, &sport);
    if (n < 0) return (uint32_t)-1;
    if (n > 0 && copy_to_user(ubuf, bounce_buf, (uint32_t)n) != 0) return (uint32_t)-1;
    ka.ip = sip; ka.port = sport;
    if (copy_to_user(uargs, &ka, sizeof(ka)) != 0) return (uint32_t)-1;
    return (uint32_t)n;
}

/* 5.2e: socket fd O_NONBLOCK bayragi (cmd 0=get, 1=set) */
static uint32_t sys_fcntl(uint32_t fd, uint32_t cmd, uint32_t arg) {
    int sid = sock_fd_sid(fd);
    if (sid < 0) return (uint32_t)-1;
    if (cmd == 0) return sock_is_nonblock(sid) ? SOCK_O_NONBLOCK : 0;
    if (cmd == 1) {
        if (sock_set_nonblock(sid, (arg & SOCK_O_NONBLOCK) ? 1 : 0) != 0)
            return (uint32_t)-1;
        return 0;
    }
    return (uint32_t)-1;
}


/* --- 5.2c: soket poll/select --- */
#define POLLIN_M 0x01
#define POLLOUT_M 0x04
#define POLLNVAL_M 0x20
#define POLLERR_M 0x10
struct upollfd_k { int32_t fd; int16_t events; int16_t revents; };

static int poll_one_fd(int32_t fd, int16_t events) {
    if (fd < 0) return 0;
    /* 5.2h: VFS fd tablosu (>=32) — regular dosyalar okuma/yazma hazir */
    if (fd >= VFS_SFD_BASE) {
        int vi = fd - VFS_SFD_BASE;
        if (vi < 0 || vi >= VFS_SFD_MAX || !vfs_sfd_tab[vi]) return POLLNVAL_M;
        int vf = vfs_sfd_tab[vi]->flags;
        int vrev = 0;
        if (vf & 1) vrev |= SOCK_POLLIN;
        if (vf & 2) vrev |= SOCK_POLLOUT;
        if (vrev == 0) vrev = SOCK_POLLIN | SOCK_POLLOUT;
        int vout = vrev & (SOCK_POLLHUP | SOCK_POLLERR);
        if (events & SOCK_POLLIN) vout |= vrev & SOCK_POLLIN;
        if (events & SOCK_POLLOUT) vout |= vrev & SOCK_POLLOUT;
        return vout;
    }
    struct task* cur = task_current();
    if (!cur || fd >= 16 || !cur->fd_table[fd].valid) return POLLNVAL_M;
    struct fd_entry* fe = &cur->fd_table[fd];
    if (fe->type == FD_SOCKET) {
        int sid = (fe->sock_id >= 0) ? fe->sock_id : sock_fd_sid((uint32_t)fd);
        if (sid < 0) return POLLNVAL_M;
        int rev = sock_poll(sid, (int)events);
        return rev < 0 ? POLLNVAL_M : rev;
    }
    int rev = 0;
    if (fe->type == FD_PIPE) {
        struct pipe* p = fe->pipe;
        if (!p) return POLLERR_M;
        uint32_t pflags;
        spin_lock_irqsave(&p->lock, &pflags);
        if (fe->pipe_write) {
            if (p->readers == 0) rev |= SOCK_POLLERR;
            if (p->count < PIPE_SIZE) rev |= SOCK_POLLOUT;
        } else {
            if (p->count > 0) rev |= SOCK_POLLIN;
            if (p->writers == 0) rev |= SOCK_POLLIN | SOCK_POLLHUP;
        }
        spin_unlock_irqrestore(&p->lock, pflags);
    } else if (fe->type == FD_CONSOLE || fe->type == FD_FILE ||
               fe->type == FD_PSEUDO) {
        /* 5.2g: dosya/konsol/sanal dosya hazir (okuma+yazma) */
        rev = SOCK_POLLIN | SOCK_POLLOUT;
    } else {
        return POLLNVAL_M;
    }
    int out = rev & (SOCK_POLLHUP | SOCK_POLLERR);
    if (events & SOCK_POLLIN) out |= rev & SOCK_POLLIN;
    if (events & SOCK_POLLOUT) out |= rev & SOCK_POLLOUT;
    return out;
}

/* ready count'u hesapla; pf dizi kernelde. revents alanlarini gunceller. */
static int poll_scan(struct upollfd_k* pf, int n, int writeback) {
    (void)writeback;
    int ready = 0;
    for (int i = 0; i < n; i++) {
        int rev = poll_one_fd(pf[i].fd, pf[i].events);
        pf[i].revents = (int16_t)rev;
        if (rev) ready++;
    }
    return ready;
}

static uint32_t sys_poll(uint32_t upfds, uint32_t nfds, uint32_t timeout_ms) {
    if (nfds > 16 || (nfds > 0 && !upfds)) return (uint32_t)-1;
    struct upollfd_k pf[16];
    uint32_t bytes = nfds * (uint32_t)sizeof(struct upollfd_k);
    if (bytes && copy_from_user(upfds, pf, bytes) != 0) return (uint32_t)-1;
    int n = (int)nfds;
    uint32_t deadline = 0xFFFFFFFFu;
    if (timeout_ms != 0xFFFFFFFFu) {
        uint32_t ticks = (timeout_ms + 9u) / 10u; /* 10ms/tick */
        deadline = timer_get_ticks() + ticks;
    }
    for (;;) {
        int ready = poll_scan(pf, n, 1);
        if (ready > 0 || timeout_ms == 0) {
            if (bytes && copy_to_user(upfds, pf, bytes) != 0) return (uint32_t)-1;
            return (uint32_t)ready;
        }
        if (signal_has_pending(task_current())) return (uint32_t)-1; /* 5.2e: EINTR */
        if (timeout_ms != 0xFFFFFFFFu && (int32_t)(timer_get_ticks() - deadline) >= 0) {
            if (bytes && copy_to_user(upfds, pf, bytes) != 0) return (uint32_t)-1;
            return 0;
        }
        task_yield();
    }
}

static uint32_t sys_select(uint32_t upair, uint32_t nfds, uint32_t timeout_ms) {
    if (!upair || nfds > 16) return (uint32_t)-1;
    uint32_t masks[2] = {0, 0};
    if (copy_from_user(upair, masks, 8) != 0) return (uint32_t)-1;
    uint32_t rmask = masks[0], wmask = masks[1];
    uint32_t deadline = 0xFFFFFFFFu;
    if (timeout_ms != 0xFFFFFFFFu) {
        uint32_t ticks = (timeout_ms + 9u) / 10u;
        deadline = timer_get_ticks() + ticks;
    }
    for (;;) {
        uint32_t rout = 0, wout = 0;
        int ready = 0;
        for (uint32_t fd = 0; fd < nfds && fd < 16; fd++) {
            if ((rmask >> fd) & 1u) {
                int rev = poll_one_fd((int32_t)fd, POLLIN_M);
                if (rev & (POLLIN_M | SOCK_POLLHUP | SOCK_POLLERR)) {
                    rout |= (1u << fd);
                    ready++;
                }
            }
            if ((wmask >> fd) & 1u) {
                int rev = poll_one_fd((int32_t)fd, POLLOUT_M);
                if (rev & (POLLOUT_M | SOCK_POLLERR)) {
                    wout |= (1u << fd);
                    ready++;
                }
            }
        }
        if (ready > 0 || timeout_ms == 0) {
            uint32_t out[2] = { rout, wout };
            if (copy_to_user(upair, out, 8) != 0) return (uint32_t)-1;
            return (uint32_t)ready;
        }
        if (signal_has_pending(task_current())) return (uint32_t)-1; /* 5.2e: EINTR */
        if (timeout_ms != 0xFFFFFFFFu && (int32_t)(timer_get_ticks() - deadline) >= 0) {
            uint32_t out[2] = { 0, 0 };
            if (copy_to_user(upair, out, 8) != 0) return (uint32_t)-1;
            return 0;
        }
        task_yield();
    }
}

/* 5.2h: 64 fd'ye kadar select — {rlo,rhi,wlo,whi} 4x32 bitmask */
static uint32_t sys_select64(uint32_t umasks, uint32_t nfds, uint32_t timeout_ms) {
    if (!umasks || nfds > 64) return (uint32_t)-1;
    uint32_t masks[4] = {0,0,0,0};
    if (copy_from_user(umasks, masks, 16) != 0) return (uint32_t)-1;
    uint32_t deadline = 0xFFFFFFFFu;
    if (timeout_ms != 0xFFFFFFFFu) {
        uint32_t ticks = (timeout_ms + 9u) / 10u;
        deadline = timer_get_ticks() + ticks;
    }
    for (;;) {
        uint32_t out[4] = {0,0,0,0};
        int ready = 0;
        for (uint32_t fd = 0; fd < nfds && fd < 64; fd++) {
            uint32_t word = fd >> 5, bit = 1u << (fd & 31);
            if (masks[word] & bit) {
                int rev = poll_one_fd((int32_t)fd, POLLIN_M);
                if (rev & (POLLIN_M | SOCK_POLLHUP | SOCK_POLLERR)) {
                    out[word] |= bit; ready++;
                }
            }
            if (masks[2 + word] & bit) {
                int rev = poll_one_fd((int32_t)fd, POLLOUT_M);
                if (rev & (POLLOUT_M | SOCK_POLLERR)) {
                    out[2 + word] |= bit; ready++;
                }
            }
        }
        if (ready > 0 || timeout_ms == 0) {
            if (copy_to_user(umasks, out, 16) != 0) return (uint32_t)-1;
            return (uint32_t)ready;
        }
        if (signal_has_pending(task_current())) return (uint32_t)-1;
        if (timeout_ms != 0xFFFFFFFFu && (int32_t)(timer_get_ticks() - deadline) >= 0) {
            uint32_t zero[4] = {0,0,0,0};
            if (copy_to_user(umasks, zero, 16) != 0) return (uint32_t)-1;
            return 0;
        }
        task_yield();
    }
}

/* 3E: mprotect — VMA bölme + mevcut PTE izin güncelleme (W^X). */
static uint32_t sys_mprotect(uint32_t addr, uint32_t len, uint32_t prot) {
    struct task* cur = task_current();
    if (!cur || !cur->cr3) return (uint32_t)-1;
    if ((prot & PROT_WRITE) && (prot & PROT_EXEC)) return (uint32_t)-1;
    if (len == 0) return 0;
    uint32_t start = addr & ~0xFFFu;
    uint32_t end = (addr + len + 0xFFFu) & ~0xFFFu;
    if (end < start || end > 0x6000000u) return (uint32_t)-1;

    /* Sınırlarda VMA böl: split at start, split at end */
    for (int pass = 0; pass < 2; pass++) {
        uint32_t at = (pass == 0) ? start : end;
        for (struct vm_area* v = cur->vmas; v; v = v->next) {
            if (at > v->start && at < v->end) {
                struct vm_area* n = (struct vm_area*)kmalloc(sizeof(struct vm_area));
                if (!n) return (uint32_t)-1;
                *n = *v;
                n->start = at;
                n->file_offset = v->file_offset + (at - v->start);
                n->next = v->next;
                v->end = at;
                v->next = n;
                break;
            }
        }
    }
    uint32_t covered = 0;
    for (struct vm_area* v = cur->vmas; v; v = v->next) {
        if (v->start < start || v->end > end) continue;
        if (v->end <= v->start) continue;
        v->prot = (int)prot;
        covered += v->end - v->start;
        for (uint32_t va = v->start; va < v->end; va += 0x1000) {
            uint64_t raw64 = paging_get_pte64_in_space(cur->cr3, va);
            if (!(raw64 & PAE_PTE_PRESENT)) continue;
            uint32_t phys = pae_pte_phys(raw64);
            uint32_t fl = PAGE_USER | PAGE_PRESENT;
            if (prot & PROT_WRITE) fl |= PAGE_RW;
            if (!(prot & PROT_EXEC)) fl |= PAGE_NX;
            if (pae_pte_low(raw64) & PAGE_COW) {
                fl |= PAGE_COW;
                fl &= ~PAGE_RW; /* CoW: ilk yazimda kirilir */
            }
            paging_map_in_space(cur->cr3, va, phys, fl);
            paging_invalidate(va);
        }
    }
    return (covered == (end - start)) ? 0 : (uint32_t)-1;
}


/* 3F: seccomp-BPF benzeri program filtresi syscall'ları */
static uint32_t sys_seccomp_set(uint32_t uprog, uint32_t len, uint32_t c) {
    (void)c;
    struct task* cur = task_current();
    if (!cur || cur->seccomp_on) return (uint32_t)-1;
    if (len == 0 || len > SECCOMP_MAX_INSNS) return (uint32_t)-1;
    uint32_t bytes = len * (uint32_t)sizeof(struct seccomp_insn);
    if (!is_user_buf_valid_big(uprog, bytes)) return (uint32_t)-1;
    struct seccomp_insn tmp[SECCOMP_MAX_INSNS];
    if (copy_from_user(uprog, tmp, bytes) != 0) return (uint32_t)-1;
    if (seccomp_validate(tmp, (int)len) != 0) return (uint32_t)-1;
    for (uint32_t i = 0; i < len; i++) cur->seccomp_prog[i] = tmp[i];
    cur->seccomp_len = (int)len;
    return 0;
}

static uint32_t sys_seccomp_on(uint32_t a, uint32_t b, uint32_t c) {
    (void)a; (void)b; (void)c;
    struct task* cur = task_current();
    if (!cur || cur->seccomp_on || cur->seccomp_len <= 0) return (uint32_t)-1;
    if (seccomp_validate(cur->seccomp_prog, cur->seccomp_len) != 0) return (uint32_t)-1;
    cur->seccomp_on = 1;
    return 0;
}
/* 3F+++: stateful seccomp map syscall'ları (206-208) */
static uint32_t sys_seccomp_map_create(uint32_t kind, uint32_t max_entries, uint32_t c) {
    (void)c;
    int id = seccomp_map_create(kind, max_entries);
    return id < 0 ? (uint32_t)-1 : (uint32_t)id;
}
static uint32_t sys_seccomp_map_set(uint32_t id, uint32_t key, uint32_t value) {
    return seccomp_map_update((int)id, key, value) == 0 ? 0 : (uint32_t)-1;
}
static uint32_t sys_seccomp_map_get(uint32_t id, uint32_t key, uint32_t uout) {
    if (!is_user_buf_valid(uout, 4)) return (uint32_t)-1;
    uint32_t v = 0;
    if (seccomp_map_lookup((int)id, key, &v) != 0) return (uint32_t)-1;
    if (copy_to_user(uout, &v, 4) != 0) return (uint32_t)-1;
    return 0;
}
/* 3F++++: user-notify / trace olay kuyrugundan oku */
static uint32_t sys_seccomp_event_get(uint32_t uout, uint32_t b, uint32_t c) {
    (void)b; (void)c;
    if (!task_current()) return (uint32_t)-1;
    uint32_t cnt = (uint32_t)seccomp_event_count();
    if (uout == 0) return cnt;
    if (!is_user_buf_valid(uout, (uint32_t)sizeof(struct seccomp_event)))
        return (uint32_t)-1;
    struct seccomp_event ev;
    if (seccomp_event_pop(&ev) != 1) return 0;
    if (copy_to_user(uout, &ev, (uint32_t)sizeof(ev)) != 0) return (uint32_t)-1;
    return 1;
}


/* 3F+++++: bloklayan supervisor yardimcilari (task_lock + schedule) */
static void seccomp_wake_supervisors_locked(void) {
    extern struct task* task_list;
    for (struct task* t = task_list; t; t = t->next)
        if (t->seccomp_evwait && t->state == TASK_BLOCKED)
            t->state = TASK_READY;
}
static void seccomp_wake_waiters_locked(uint32_t id) {
    extern struct task* task_list;
    for (struct task* t = task_list; t; t = t->next) {
        if (t->seccomp_wait_id == id) {
            t->seccomp_wait_id = 0;
            if (t->state == TASK_BLOCKED) t->state = TASK_READY;
        }
    }
}
static struct task* task_find_pid_locked(int pid) {
    extern struct task* task_list;
    for (struct task* t = task_list; t; t = t->next)
        if (t->pid == pid) return t;
    return 0;
}
static uint32_t sys_seccomp_supervisor(uint32_t enable, uint32_t b, uint32_t c) {
    (void)b; (void)c;
    struct task* cur = task_current();
    if (!cur || cur->uid != 0) return (uint32_t)-1;
    seccomp_super_set_mode(enable ? 1 : 0);
    return 0;
}
static uint32_t sys_seccomp_attach(uint32_t pid, uint32_t b, uint32_t c) {
    (void)b; (void)c;
    struct task* cur = task_current();
    if (!cur || cur->uid != 0 || (int)pid <= 0) return (uint32_t)-1;
    uint32_t flags;
    spin_lock_irqsave(&task_lock, &flags);
    struct task* t = task_find_pid_locked((int)pid);
    if (t && t != cur) t->seccomp_listener = cur->pid;
    else t = 0;
    spin_unlock_irqrestore(&task_lock, flags);
    return t ? 0 : (uint32_t)-1;
}
static uint32_t sys_seccomp_event_wait(uint32_t uout, uint32_t b, uint32_t c) {
    (void)b; (void)c;
    struct task* cur = task_current();
    if (!cur || cur->uid != 0) return (uint32_t)-1;
    if (!uout || !is_user_buf_valid(uout, (uint32_t)sizeof(struct seccomp_super_event)))
        return (uint32_t)-1;
    for (;;) {
        uint32_t flags;
        struct seccomp_super_event ev;
        spin_lock_irqsave(&task_lock, &flags);
        int r = seccomp_super_next_for((uint32_t)cur->pid, &ev);
        if (r == 1) {
            cur->seccomp_evwait = 0;
            spin_unlock_irqrestore(&task_lock, flags);
            if (copy_to_user(uout, &ev, (uint32_t)sizeof(ev)) != 0) return (uint32_t)-1;
            return 1;
        }
        if (signal_has_pending(cur)) {
            cur->seccomp_evwait = 0;
            spin_unlock_irqrestore(&task_lock, flags);
            return (uint32_t)-1;
        }
        cur->seccomp_evwait = 1;
        cur->state = TASK_BLOCKED;
        spin_unlock_irqrestore(&task_lock, flags);
        schedule();
    }
}
static uint32_t sys_seccomp_event_reply(uint32_t id, uint32_t action, uint32_t value) {
    struct task* cur = task_current();
    if (!cur || cur->uid != 0) return (uint32_t)-1;
    uint32_t flags;
    spin_lock_irqsave(&task_lock, &flags);
    uint32_t l = seccomp_super_listener_of(id);
    if (l == 0xFFFFFFFFu || (l != 0 && l != (uint32_t)cur->pid)) {
        spin_unlock_irqrestore(&task_lock, flags);
        return (uint32_t)-1;
    }
    int r = seccomp_super_reply(id, (int32_t)action, (int32_t)value);
    if (r == 0) seccomp_wake_waiters_locked(id);
    spin_unlock_irqrestore(&task_lock, flags);
    return r == 0 ? 0 : (uint32_t)-1;
}
static uint32_t sys_seccomp_event_cancel(uint32_t id, uint32_t b, uint32_t c) {
    (void)b; (void)c;
    struct task* cur = task_current();
    if (!cur || cur->uid != 0) return (uint32_t)-1;
    uint32_t flags;
    spin_lock_irqsave(&task_lock, &flags);
    uint32_t l = seccomp_super_listener_of(id);
    if (l == 0xFFFFFFFFu || (l != 0 && l != (uint32_t)cur->pid)) {
        spin_unlock_irqrestore(&task_lock, flags);
        return (uint32_t)-1;
    }
    int r = seccomp_super_abort(id);
    if (r == 0) seccomp_wake_waiters_locked(id);
    spin_unlock_irqrestore(&task_lock, flags);
    return r == 0 ? 0 : (uint32_t)-1;
}
static int seccomp_blocking_tracee(struct task* cur, uint32_t kind, uint32_t nr,
                                   const uint32_t args[3], uint32_t listener,
                                   int32_t* out_action, int32_t* out_value) {
    uint32_t id = 0, flags;
    spin_lock_irqsave(&task_lock, &flags);
    int rr = seccomp_super_record_for(kind, nr, args, (uint32_t)cur->pid, listener, &id);
    if (rr == 0) seccomp_wake_supervisors_locked();
    spin_unlock_irqrestore(&task_lock, flags);
    if (rr != 0) return -1;
    for (;;) {
        int32_t action = 0, value = 0;
        spin_lock_irqsave(&task_lock, &flags);
        int rdy = seccomp_super_result(id, &action, &value);
        if (rdy == 1) {
            cur->seccomp_wait_id = 0;
            (void)seccomp_super_consume(id);
            spin_unlock_irqrestore(&task_lock, flags);
            *out_action = action; *out_value = value;
            return 0;
        }
        if (rdy < 0) { /* supervisor iptal etti */
            cur->seccomp_wait_id = 0;
            spin_unlock_irqrestore(&task_lock, flags);
            *out_action = SECCOMP_SUPER_ERRNO; *out_value = 4; /* EINTR */
            return 0;
        }
        if (signal_has_pending(cur)) { /* sinyal: olayi iptal, EINTR */
            cur->seccomp_wait_id = 0;
            (void)seccomp_super_abort(id);
            spin_unlock_irqrestore(&task_lock, flags);
            *out_action = SECCOMP_SUPER_ERRNO; *out_value = 4;
            return 0;
        }
        cur->seccomp_wait_id = id;
        cur->state = TASK_BLOCKED;
        spin_unlock_irqrestore(&task_lock, flags);
        schedule();
    }
}
/* 3F++++++: donanim debug register erisimi (32-bit ring0) */
static inline uint32_t dbg_read_dr6(void) {
    uint32_t v;
    asm volatile("mov %%dr6, %0" : "=r"(v));
    return v;
}
static inline void dbg_write_dr6(uint32_t v) {
    asm volatile("mov %0, %%dr6" : : "r"(v));
}
static inline void dbg_write_dr7(uint32_t v) {
    asm volatile("mov %0, %%dr7" : : "r"(v));
}

void task_dbg_cpu_clear(void) {
    uint32_t z = 0;
    dbg_write_dr7(0);           /* once etkinlik bitsiz: DR0-3 yazimi guvenli */
    asm volatile("mov %0, %%dr0" : : "r"(z));
    asm volatile("mov %0, %%dr1" : : "r"(z));
    asm volatile("mov %0, %%dr2" : : "r"(z));
    asm volatile("mov %0, %%dr3" : : "r"(z));
    dbg_write_dr6(0);
}

void task_dbg_cpu_sync(struct task* t, uint32_t cs) {
    if (!t || (cs & 3u) != 3u || !t->dbg_active ||
        !seccomp_dr7_active(t->dbg_regs[7]) || !seccomp_dr7_valid(t->dbg_regs[7])) {
        task_dbg_cpu_clear();
        if (t) t->dbg_loaded = 0;
        return;
    }
    asm volatile("mov %0, %%dr0" : : "r"(t->dbg_regs[0]));
    asm volatile("mov %0, %%dr1" : : "r"(t->dbg_regs[1]));
    asm volatile("mov %0, %%dr2" : : "r"(t->dbg_regs[2]));
    asm volatile("mov %0, %%dr3" : : "r"(t->dbg_regs[3]));
    dbg_write_dr6(0);           /* eski B0-B3/BS durumunu temizle */
    dbg_write_dr7(t->dbg_regs[7]);
    t->dbg_loaded = 1;
}

/* 3F++++++: kullanici alani yardimcilari (PTRACE_PEEKUSER/POKEUSER) */
static int ptrace_user_read(struct task* t, uint32_t off, uint32_t* out) {
    if (!t || !out || !seccomp_ptrace_user_off_valid(off)) return -1;
    if (off < 32u) {
        uint32_t idx = 0;
        if (!seccomp_user_dr_index(off, &idx)) return -1;
        *out = t->dbg_regs[idx];
        return 0;
    }
    struct registers* tr = (struct registers*)t->seccomp_regs;
    if (!tr) return -1;
    switch (off) {
        case SECCOMP_USER_EFLAGS: *out = tr->eflags; return 0;
        case SECCOMP_USER_EAX:    *out = tr->eax; return 0;
        case SECCOMP_USER_EBX:    *out = tr->ebx; return 0;
        case SECCOMP_USER_ECX:    *out = tr->ecx; return 0;
        case SECCOMP_USER_EDX:    *out = tr->edx; return 0;
        case SECCOMP_USER_ESI:    *out = tr->esi; return 0;
        case SECCOMP_USER_EDI:    *out = tr->edi; return 0;
        case SECCOMP_USER_EBP:    *out = tr->ebp; return 0;
        case SECCOMP_USER_ESP:    *out = tr->useresp; return 0;
        case SECCOMP_USER_EIP:    *out = tr->eip; return 0;
        default: return -1;
    }
}

static int ptrace_user_write(struct task* t, uint32_t off, uint32_t value) {
    if (!t || !seccomp_ptrace_user_off_valid(off)) return -1;
    if (off < 32u) {
        uint32_t idx = 0;
        if (!seccomp_user_dr_index(off, &idx)) return -1;
        if (idx == 7) {
            if (!seccomp_dr7_valid(value)) return -1;
            t->dbg_regs[7] = value;
            t->dbg_active = (uint8_t)seccomp_dr7_active(value);
            t->dbg_loaded = 0; /* tracee kullaniciya donerken yuklenir */
            if (!t->dbg_active) task_dbg_cpu_clear();
        } else {
            t->dbg_regs[idx] = value;
        }
        return 0;
    }
    struct registers* tr = (struct registers*)t->seccomp_regs;
    if (!tr) return -1;
    switch (off) {
        case SECCOMP_USER_EFLAGS: tr->eflags = value; return 0;
        case SECCOMP_USER_EAX:    tr->eax = value; return 0;
        case SECCOMP_USER_EBX:    tr->ebx = value; return 0;
        case SECCOMP_USER_ECX:    tr->ecx = value; return 0;
        case SECCOMP_USER_EDX:    tr->edx = value; return 0;
        case SECCOMP_USER_ESI:    tr->esi = value; return 0;
        case SECCOMP_USER_EDI:    tr->edi = value; return 0;
        case SECCOMP_USER_EBP:    tr->ebp = value; return 0;
        case SECCOMP_USER_ESP:    tr->useresp = value; return 0;
        case SECCOMP_USER_EIP:    tr->eip = value; return 0;
        default: return -1;
    }
}

/* 3F++++++: #DB (TF veya DR0-3) sonrasi supervisor trace olayi; 1=yakalandi */
int seccomp_ptrace_dbg(struct registers* regs) {
    struct task* cur = task_current();
    if (!cur || !regs) return 0;
    uint32_t dr6 = dbg_read_dr6();
    if (cur->dbg_active && (dr6 & 0xFu) != 0) {
        uint32_t bits = dr6 & 0xFu;
        uint32_t hitaddr = 0;
        if (bits & 1u) hitaddr = cur->dbg_regs[0];
        else if (bits & 2u) hitaddr = cur->dbg_regs[1];
        else if (bits & 4u) hitaddr = cur->dbg_regs[2];
        else if (bits & 8u) hitaddr = cur->dbg_regs[3];
        /* DR7/DR6 temizle, tekrar tetiklenmeyi engelle; EIP ilerletilmez. */
        cur->dbg_active = 0;
        cur->dbg_regs[6] = 0;
        cur->dbg_regs[7] = 0;
        cur->dbg_loaded = 0;
        task_dbg_cpu_clear();
        regs->eflags &= ~0x100u;
        cur->ptrace_ss = 0;
        if ((regs->cs & 3u) != 3u) return 1; /* cekirdek #DB: sessizce yut */
        cur->seccomp_regs = regs;
        uint32_t args[3] = { regs->eip, dr6, hitaddr };
        int32_t sa = SECCOMP_SUPER_ALLOW, sv = 0;
        (void)seccomp_blocking_tracee(cur, 1u, SECCOMP_EVENT_DRBREAK, args,
                                      (uint32_t)cur->seccomp_listener, &sa, &sv);
        if (sa == SECCOMP_SUPER_ERRNO) regs->eax = (uint32_t)(-(int32_t)sv);
        else if (sa == SECCOMP_SUPER_RETVAL) regs->eax = (uint32_t)sv;
        regs->eflags &= ~0x100u;
        cur->seccomp_regs = 0;
        return 1;
    }
    if (!cur->ptrace_ss || (regs->cs & 3u) != 3u) return 0;
    regs->eflags &= ~0x100u;
    cur->ptrace_ss = 0;
    dbg_write_dr6(0);
    cur->seccomp_regs = regs;
    uint32_t args[3] = { regs->eip, regs->eax, regs->eflags };
    int32_t sa = SECCOMP_SUPER_ALLOW, sv = 0;
    (void)seccomp_blocking_tracee(cur, 1u, SECCOMP_EVENT_SINGLESTEP, args,
                                  (uint32_t)cur->seccomp_listener, &sa, &sv);
    if (sa == SECCOMP_SUPER_ERRNO) regs->eax = (uint32_t)(-(int32_t)sv);
    else if (sa == SECCOMP_SUPER_RETVAL) regs->eax = (uint32_t)sv;
    regs->eflags &= ~0x100u;
    cur->seccomp_regs = 0;
    return 1;
}

/* 3F+++++: ptrace register/memory/single-step (supervisor + bloklu tracee) */
static int ptrace_allowed(struct task* cur, struct task* t) {
    if (!cur || !t || cur->uid != 0 || !t->seccomp_regs) return 0;
    if (t->seccomp_listener != 0 && t->seccomp_listener != cur->pid) return 0;
    if (t->seccomp_listener == 0 && !seccomp_super_mode()) return 0;
    return 1;
}
static int ptrace_read_u32(struct task* t, uint32_t addr, uint32_t* out) {
    if ((addr & 0xFFFu) > 0xFFCu) return -1;
    uint32_t cr3 = t->cr3 ? t->cr3 : paging_kernel_cr3();
    uint64_t pte = paging_get_pte64_in_space(cr3, addr & ~0xFFFu);
    if (!(pte & PAE_PTE_PRESENT)) return -1;
    void* m = paging_scratch_phys(pae_pte_phys(pte) & ~0xFFFu);
    memcpy(out, (uint8_t*)m + (addr & 0xFFFu), 4);
    return 0;
}
static int ptrace_write_u32(struct task* t, uint32_t addr, uint32_t val) {
    if ((addr & 0xFFFu) > 0xFFCu) return -1;
    uint32_t cr3 = t->cr3 ? t->cr3 : paging_kernel_cr3();
    uint32_t va = addr & ~0xFFFu;
    uint64_t pte = paging_get_pte64_in_space(cr3, va);
    if (!(pte & PAE_PTE_PRESENT)) return -1;
    uint32_t low = pae_pte_low(pte);
    if ((low & PAGE_COW) || !(low & PAE_PTE_RW)) {
        uint32_t old_frame = pae_pte_phys(pte) & ~0xFFFu;
        uint32_t flags = (low & 0xFFFu) | PAGE_RW | PAGE_USER;
        flags &= ~(uint32_t)(PAGE_COW | PAGE_PRESENT);
        if (pae_pte_is_nx(pte)) flags |= PAGE_NX;
        uint32_t dst_frame = old_frame;
        if (pmm_get_ref(old_frame) > 1) {
            uint32_t nf = pmm_alloc_frame();
            if (!nf) return -1;
            static uint8_t tmp[4096];
            void* src = paging_scratch_phys(old_frame);
            memcpy(tmp, src, 4096);
            void* dst = paging_scratch_phys(nf);
            memcpy(dst, tmp, 4096);
            pmm_dec_ref(old_frame);
            dst_frame = nf;
        }
        paging_map_in_space(cr3, va, dst_frame, flags);
        pte = paging_get_pte64_in_space(cr3, va);
        if (!(pte & PAE_PTE_PRESENT)) return -1;
    }
    void* m = paging_scratch_phys(pae_pte_phys(pte) & ~0xFFFu);
    memcpy((uint8_t*)m + (addr & 0xFFFu), &val, 4);
    return 0;
}
static uint32_t sys_ptrace_getregs(uint32_t pid, uint32_t uout, uint32_t c) {
    (void)c;
    struct task* cur = task_current();
    if (!cur || cur->uid != 0) return (uint32_t)-1;
    if (!is_user_buf_valid(uout, (uint32_t)sizeof(struct registers))) return (uint32_t)-1;
    uint32_t flags; struct registers tmp; int ok = 0;
    spin_lock_irqsave(&task_lock, &flags);
    struct task* t = task_find_pid_locked((int)pid);
    if (ptrace_allowed(cur, t)) { memcpy(&tmp, t->seccomp_regs, sizeof(tmp)); ok = 1; }
    spin_unlock_irqrestore(&task_lock, flags);
    if (!ok) return (uint32_t)-1;
    return copy_to_user(uout, &tmp, (uint32_t)sizeof(tmp)) == 0 ? 0 : (uint32_t)-1;
}
static uint32_t sys_ptrace_setregs(uint32_t pid, uint32_t uin, uint32_t c) {
    (void)c;
    struct task* cur = task_current();
    if (!cur || cur->uid != 0) return (uint32_t)-1;
    struct registers in;
    if (copy_from_user(uin, &in, (uint32_t)sizeof(in)) != 0) return (uint32_t)-1;
    uint32_t flags; int ok = 0;
    spin_lock_irqsave(&task_lock, &flags);
    struct task* t = task_find_pid_locked((int)pid);
    if (ptrace_allowed(cur, t)) {
        struct registers* tr = (struct registers*)t->seccomp_regs;
        uint32_t cs = tr->cs, ss = tr->ss, ds = tr->ds;
        uint32_t ino = tr->int_no, err = tr->err_code;
        *tr = in;
        tr->cs = cs; tr->ss = ss; tr->ds = ds;
        tr->int_no = ino; tr->err_code = err;
        ok = 1;
    }
    spin_unlock_irqrestore(&task_lock, flags);
    return ok ? 0 : (uint32_t)-1;
}
static uint32_t sys_ptrace_peekdata(uint32_t pid, uint32_t addr, uint32_t uout) {
    struct task* cur = task_current();
    if (!cur || cur->uid != 0) return (uint32_t)-1;
    if (!is_user_buf_valid(uout, 4)) return (uint32_t)-1;
    uint32_t flags, val = 0; int ok = 0;
    spin_lock_irqsave(&task_lock, &flags);
    struct task* t = task_find_pid_locked((int)pid);
    if (ptrace_allowed(cur, t) && ptrace_read_u32(t, addr, &val) == 0) ok = 1;
    spin_unlock_irqrestore(&task_lock, flags);
    if (!ok) return (uint32_t)-1;
    return copy_to_user(uout, &val, 4) == 0 ? 0 : (uint32_t)-1;
}
static uint32_t sys_ptrace_pokedata(uint32_t pid, uint32_t addr, uint32_t value) {
    struct task* cur = task_current();
    if (!cur || cur->uid != 0) return (uint32_t)-1;
    uint32_t flags; int ok = 0;
    spin_lock_irqsave(&task_lock, &flags);
    struct task* t = task_find_pid_locked((int)pid);
    if (ptrace_allowed(cur, t) && ptrace_write_u32(t, addr, value) == 0) ok = 1;
    spin_unlock_irqrestore(&task_lock, flags);
    return ok ? 0 : (uint32_t)-1;
}
static uint32_t sys_ptrace_singlestep(uint32_t pid, uint32_t enable, uint32_t c) {
    (void)c;
    struct task* cur = task_current();
    if (!cur || cur->uid != 0) return (uint32_t)-1;
    uint32_t flags; int ok = 0;
    spin_lock_irqsave(&task_lock, &flags);
    struct task* t = task_find_pid_locked((int)pid);
    if (ptrace_allowed(cur, t) && t->seccomp_regs &&
        (seccomp_super_mode() || t->seccomp_listener)) {
        struct registers* tr = (struct registers*)t->seccomp_regs;
        if (enable) { t->ptrace_ss = 1; tr->eflags |= 0x100u; }
        else { t->ptrace_ss = 0; tr->eflags &= ~0x100u; }
        ok = 1;
    }
    spin_unlock_irqrestore(&task_lock, flags);
    return ok ? 0 : (uint32_t)-1;
}
static uint32_t sys_ptrace_peekuser(uint32_t pid, uint32_t off, uint32_t uout) {
    struct task* cur = task_current();
    if (!cur || cur->uid != 0) return (uint32_t)-1;
    if (!seccomp_ptrace_user_off_valid(off)) return (uint32_t)-1;
    if (!is_user_buf_valid(uout, 4)) return (uint32_t)-1;
    uint32_t flags, val = 0; int ok = 0;
    spin_lock_irqsave(&task_lock, &flags);
    struct task* t = task_find_pid_locked((int)pid);
    if (ptrace_allowed(cur, t) && ptrace_user_read(t, off, &val) == 0) ok = 1;
    spin_unlock_irqrestore(&task_lock, flags);
    if (!ok) return (uint32_t)-1;
    return copy_to_user(uout, &val, 4) == 0 ? 0 : (uint32_t)-1;
}
static uint32_t sys_ptrace_pokeuser(uint32_t pid, uint32_t off, uint32_t value) {
    struct task* cur = task_current();
    if (!cur || cur->uid != 0) return (uint32_t)-1;
    if (!seccomp_ptrace_user_off_valid(off)) return (uint32_t)-1;
    uint32_t flags; int ok = 0;
    spin_lock_irqsave(&task_lock, &flags);
    struct task* t = task_find_pid_locked((int)pid);
    if (ptrace_allowed(cur, t) && ptrace_user_write(t, off, value) == 0) ok = 1;
    spin_unlock_irqrestore(&task_lock, flags);
    return ok ? 0 : (uint32_t)-1;
}

/* 3D-genişletme: LSM yol kuralı yönetimi (yalnız root) *//* 3D-genişletme: LSM yol kuralı yönetimi (yalnız root) */
static uint32_t sys_lsm_rule(uint32_t upath, uint32_t ops, uint32_t allow) {
    struct task* cur = task_current();
    if (!cur || cur->uid != 0) return (uint32_t)-1;
    char kpath[VFS_PATH_MAX];
    if (copy_user_str(upath, kpath, sizeof(kpath)) < 0) return (uint32_t)-1;
    if (ops == 0 || ops > LSM_OP_ALL) return (uint32_t)-1;
    return (lsm_add_rule(kpath, ops, allow ? 1 : 0) == 0) ? 0 : (uint32_t)-1;
}

static uint32_t sys_lsm_task_rule(uint32_t ulabel, uint32_t uprefix, uint32_t opflag) {
    struct task* cur = task_current();
    if (!cur || cur->uid != 0) return (uint32_t)-1;
    char klabel[LSM_LABEL_LEN];
    char kprefix[VFS_PATH_MAX];
    if (copy_user_str(ulabel, klabel, sizeof(klabel)) < 0) return (uint32_t)-1;
    if (copy_user_str(uprefix, kprefix, sizeof(kprefix)) < 0) return (uint32_t)-1;
    uint32_t ops = opflag & 0xFFu;
    int allow = (opflag & 0x100u) ? 1 : 0;
    if (ops == 0 || ops > LSM_OP_ALL) return (uint32_t)-1;
    return lsm_add_task_rule(klabel, kprefix, ops, allow) == 0 ? 0 : (uint32_t)-1;
}

static uint32_t sys_lsm_label(uint32_t ulabel, uint32_t b, uint32_t c) {
    (void)b; (void)c;
    struct task* cur = task_current();
    if (!cur || cur->uid != 0) return (uint32_t)-1;
    char klabel[LSM_LABEL_LEN];
    if (copy_user_str(ulabel, klabel, sizeof(klabel)) < 0) return (uint32_t)-1;
    for (int i = 0; i < LSM_LABEL_LEN; i++) cur->lsm_label[i] = klabel[i];
    lsm_set_domain(cur->lsm_label);
    return 0;
}

/* 3D+++: SELinux benzeri rol:tip baglami -> task etiketi */
static uint32_t sys_lsm_context(uint32_t urole, uint32_t utype, uint32_t c) {
    (void)c;
    struct task* cur = task_current();
    if (!cur || cur->uid != 0) return (uint32_t)-1;
    char role[16], type[16];
    int rl = copy_user_str(urole, role, sizeof(role));
    int tl = copy_user_str(utype, type, sizeof(type));
    if (rl <= 0 || tl <= 0 || rl > 14 || tl > 14 || rl + 1 + tl >= LSM_LABEL_LEN)
        return (uint32_t)-1;
    int pos = 0;
    for (int i = 0; i < rl; i++) cur->lsm_label[pos++] = role[i];
    cur->lsm_label[pos++] = ':';
    for (int i = 0; i < tl; i++) cur->lsm_label[pos++] = type[i];
    cur->lsm_label[pos] = '\0';
    lsm_set_domain(cur->lsm_label);
    return 0;
}

/* 3D++++: LSM baglam gecis kurali (root) — EXEC gecisleri */
static uint32_t sys_lsm_trans_rule(uint32_t ufrom, uint32_t uprefix, uint32_t uto) {
    struct task* cur = task_current();
    if (!cur || cur->uid != 0) return (uint32_t)-1;
    char from[LSM_LABEL_LEN], prefix[LSM_PREFIX_LEN], to[LSM_LABEL_LEN];
    if (copy_user_str(ufrom, from, sizeof(from)) < 0) return (uint32_t)-1;
    if (copy_user_str(uprefix, prefix, sizeof(prefix)) < 0) return (uint32_t)-1;
    if (copy_user_str(uto, to, sizeof(to)) < 0) return (uint32_t)-1;
    return lsm_add_transition(from, prefix, LSM_OP_EXEC, to) == 0 ? 0 : (uint32_t)-1;
}
/* 3D++++: gecis uygula; uygulanirsa gorev etiketi guncellenir */
static uint32_t sys_lsm_trans_apply(uint32_t upath, uint32_t ops, uint32_t c) {
    (void)c;
    struct task* cur = task_current();
    if (!cur) return (uint32_t)-1;
    if (ops == 0 || ops > LSM_OP_ALL) return (uint32_t)-1;
    char kpath[VFS_PATH_MAX];
    if (copy_user_str(upath, kpath, sizeof(kpath)) < 0) return (uint32_t)-1;
    int r = lsm_transition(kpath, ops);
    if (r < 0) return (uint32_t)-1;
    if (r == 1) {
        const char* nd = lsm_get_domain();
        int i = 0;
        for (; i < LSM_LABEL_LEN - 1 && nd[i]; i++) cur->lsm_label[i] = nd[i];
        for (; i < LSM_LABEL_LEN; i++) cur->lsm_label[i] = '\0';
    }
    return (uint32_t)r;
}
/* 3D++++: MLS gorev seviye/kategorileri */
static uint32_t sys_lsm_mls_set(uint32_t level, uint32_t cats, uint32_t c) {
    (void)c;
    struct task* cur = task_current();
    if (!cur || cur->uid != 0) return (uint32_t)-1;
    if (level > LSM_MLS_MAX_LEVEL || (cats & ~LSM_MLS_MAX_CATS) != 0) return (uint32_t)-1;
    cur->mls_level = level;
    cur->mls_cats = cats;
    cur->mls_range_lo = LSM_MLS_PACK_LO(level, level, cats);
    cur->mls_range_hi = LSM_MLS_PACK_HI(cats);
    lsm_set_mls(level, cats);
    return 0;
}
/* 3D++++: MLS yol etiketi */
static uint32_t sys_lsm_mls_path(uint32_t uprefix, uint32_t level, uint32_t cats) {
    struct task* cur = task_current();
    if (!cur || cur->uid != 0) return (uint32_t)-1;
    if (level > LSM_MLS_MAX_LEVEL || (cats & ~LSM_MLS_MAX_CATS) != 0) return (uint32_t)-1;
    char prefix[LSM_PREFIX_LEN];
    if (copy_user_str(uprefix, prefix, sizeof(prefix)) < 0) return (uint32_t)-1;
    return lsm_set_path_mls(prefix, level, cats) == 0 ? 0 : (uint32_t)-1;
}
static uint32_t sys_lsm_mls_range_path(uint32_t uprefix, uint32_t lo, uint32_t hi) {
    struct task* cur = task_current();
    if (!cur || cur->uid != 0) return (uint32_t)-1;
    char prefix[LSM_PREFIX_LEN];
    if (copy_user_str(uprefix, prefix, sizeof(prefix)) < 0) return (uint32_t)-1;
    return lsm_set_path_mls_range(prefix, lo, hi) == 0 ? 0 : (uint32_t)-1;
}
static uint32_t sys_lsm_mls_range_set(uint32_t lo, uint32_t hi, uint32_t c) {
    (void)c;
    struct task* cur = task_current();
    if (!cur || cur->uid != 0) return (uint32_t)-1;
    uint32_t ll = LSM_MLS_LL(lo), hl = LSM_MLS_HL(lo);
    if (ll > LSM_MLS_MAX_LEVEL || hl > LSM_MLS_MAX_LEVEL || ll > hl) return (uint32_t)-1;
    cur->mls_range_lo = lo; cur->mls_range_hi = hi;
    cur->mls_level = hl; cur->mls_cats = LSM_MLS_PACK_HI(hi);
    lsm_set_mls_range(lo, hi);
    return 0;
}
static uint32_t sys_lsm_mls_range_get(uint32_t uout, uint32_t b, uint32_t c) {
    (void)b; (void)c;
    if (!uout || !is_user_buf_valid(uout, 8)) return (uint32_t)-1;
    uint32_t out[2];
    lsm_get_mls_range(&out[0], &out[1]);
    if (copy_to_user(uout, out, 8) != 0) return (uint32_t)-1;
    return 0;
}
static uint32_t sys_lsm_te_rule(uint32_t usubj, uint32_t uobj, uint32_t opallow) {
    struct task* cur = task_current();
    if (!cur || cur->uid != 0) return (uint32_t)-1;
    char st[LSM_LABEL_LEN], ot[LSM_LABEL_LEN];
    if (copy_user_str(usubj, st, sizeof(st)) < 0) return (uint32_t)-1;
    if (copy_user_str(uobj, ot, sizeof(ot)) < 0) return (uint32_t)-1;
    uint32_t ops = opallow & 0xFFu;
    int allow = (opallow & 0x100u) ? 1 : 0;
    return lsm_add_te_rule(st, ot, ops, allow) == 0 ? 0 : (uint32_t)-1;
}
static uint32_t sys_lsm_path_type(uint32_t uprefix, uint32_t utype, uint32_t c) {
    (void)c;
    struct task* cur = task_current();
    if (!cur || cur->uid != 0) return (uint32_t)-1;
    char prefix[LSM_PREFIX_LEN], type[LSM_LABEL_LEN];
    if (copy_user_str(uprefix, prefix, sizeof(prefix)) < 0) return (uint32_t)-1;
    if (copy_user_str(utype, type, sizeof(type)) < 0) return (uint32_t)-1;
    return lsm_set_path_type(prefix, type) == 0 ? 0 : (uint32_t)-1;
}
static uint32_t sys_lsm_profile_mode(uint32_t ulabel, uint32_t mode, uint32_t c) {
    (void)c;
    struct task* cur = task_current();
    if (!cur || cur->uid != 0) return (uint32_t)-1;
    char label[LSM_LABEL_LEN];
    if (copy_user_str(ulabel, label, sizeof(label)) < 0) return (uint32_t)-1;
    return lsm_set_profile_mode(label, (int)mode) == 0 ? 0 : (uint32_t)-1;
}

static uint32_t sys_lsm_clear(uint32_t a, uint32_t b, uint32_t c) {
    (void)a; (void)b; (void)c;
    struct task* cur = task_current();
    if (!cur || cur->uid != 0) return (uint32_t)-1;
    lsm_clear_rules();
    lsm_clear_transitions();
    lsm_mls_reset();
    lsm_clear_te();
    lsm_clear_path_types();
    lsm_clear_profiles();
    cur->mls_level = 0;
    cur->mls_cats = 0;
    cur->mls_range_lo = 0;
    cur->mls_range_hi = 0;
    lsm_set_mls(0, 0);
    return 0;
}

/* Syscall iç dağıtıcısı - dış sarmalayıcı debug registerları yönetir */
static void syscall_dispatch(struct registers* regs) {
    syscall_cur_regs = regs;
    uint32_t call_no = regs->eax;
    uint32_t arg1 = regs->ebx;
    uint32_t arg2 = regs->ecx;
    uint32_t arg3 = regs->edx;
    // Debug: sessiz (12A/12B doğrulaması için serial'da sadece [12A]/[12B] logları)

    // Syscall sayısı kontrolü (13F: CLONE=130 için 256)
    if (call_no >= 256 || !syscall_table[call_no]) {
        /* 3D-güvenlik: tablo dışına okuma (OOB) yapma; sadece nr yaz */
        serial_puts("[SYSCALL] Unknown "); serial_puthex(call_no); serial_puts("\n");
        vga_puts("[SYSCALL] Unknown 0x"); vga_puthex(call_no); vga_puts("\n");
        regs->eax = (uint32_t)-1;
        return;
    }
    /* 23.5: görev sandbox zoru (varsayılan kapalı; açan görev maskeye uyar) */
    {
        struct task* st = task_current();
        if (st && st->sb_on && !sb_check(st->sb_mask, call_no)) {
            regs->eax = (uint32_t)-1;
            return;
        }
        /* 3F: seccomp-BPF benzeri program filtresi (girisdönüşsüz). */
        if (st && st->seccomp_on && st->seccomp_len > 0) {
            struct seccomp_data sd;
            sd.arch = SECCOMP_AUDIT_ARCH_I386;
            sd.nr = call_no;
            sd.instruction_pointer = regs->eip;
            sd.args[0] = arg1; sd.args[1] = arg2; sd.args[2] = arg3;
            sd.args[3] = 0; sd.args[4] = 0; sd.args[5] = 0;
            int act = SECCOMP_ACT_KILL;
            if (seccomp_run_data(st->seccomp_prog, st->seccomp_len, &sd, &act) != 0)
                act = SECCOMP_ACT_KILL;
            if (act == SECCOMP_ACT_DENY) {
                regs->eax = (uint32_t)-1;
                return;
            }
            if (act == SECCOMP_ACT_NOTIFY || act == SECCOMP_ACT_TRACE) {
                uint32_t kind = (act == SECCOMP_ACT_NOTIFY) ? 0u : 1u;
                if (seccomp_super_mode() || st->seccomp_listener != 0) {
                    int32_t sa = SECCOMP_SUPER_ALLOW, sv = 0;
                    st->seccomp_regs = regs;
                    int br = seccomp_blocking_tracee(st, kind, call_no, sd.args,
                                                     (uint32_t)st->seccomp_listener,
                                                     &sa, &sv);
                    st->seccomp_regs = 0;
                    if (br != 0) {
                        regs->eax = (uint32_t)-1;
                        return;
                    }
                    if (sa == SECCOMP_SUPER_ERRNO) {
                        regs->eax = (uint32_t)(-(int32_t)sv);
                        return;
                    }
                    if (sa == SECCOMP_SUPER_RETVAL) {
                        regs->eax = (uint32_t)sv;
                        return;
                    }
                    /* SECCOMP_SUPER_ALLOW: asagida normal syscall calisir */
                } else {
                    (void)seccomp_event_record(kind, call_no, sd.args, (uint32_t)st->pid);
                    regs->eax = (uint32_t)-38; /* -ENOSYS: supervisor yok */
                    return;
                }
            }
            if (act == SECCOMP_ACT_KILL) {
                serial_puts("[SECCOMP] kill nr="); serial_puthex(call_no);
                serial_puts(" pid="); serial_puthex((uint32_t)st->pid);
                serial_puts("\n");
                st->exit_status = 137; /* 128+SIGKILL benzeri */
                regs->eax = (uint32_t)-1;
                extern void task_exit(void);
                task_exit();
                return;
            }
        }
    }
    /* 3D/3D++/3D++++: görev domain + MLS etiketini LSM'ye uygula */
    {
        struct task* lt = task_current();
        lsm_set_domain(lt ? lt->lsm_label : "");
        if (lt && (lt->mls_range_lo || lt->mls_range_hi))
            lsm_set_mls_range(lt->mls_range_lo, lt->mls_range_hi);
        else
            lsm_set_mls(lt ? lt->mls_level : 0, lt ? lt->mls_cats : 0);
    }
    /* 3D: LSM syscall hook zinciri (varsayılan izin; politika eklenebilir) */
    if (lsm_syscall((int)call_no) != 0) {
        regs->eax = (uint32_t)-1;
        return;
    }
    /* 1.2: görevin mount namespace'ini VFS için etkinleştir */
    {
        struct task* vt = task_current();
        if (vt) vfs_ns_switch(vt->mnt_ns);
    }
    regs->eax = syscall_table[call_no](arg1, arg2, arg3);
    /* 3F++++++: basarili exec debug register durumunu sifirlar (CPU zaten temiz) */
    if (call_no == SYS_EXEC && regs->eax == 0) {
        struct task* et = task_current();
        if (et) {
            for (int i = 0; i < 8; i++) et->dbg_regs[i] = 0;
            et->dbg_active = 0;
            et->dbg_loaded = 0;
            et->ptrace_ss = 0;
        }
        task_dbg_cpu_clear();
    }
    /* 12G-2: kullanıcıya dönerken bekleyen sinyali gerçek trap çerçevesine teslim et */
    {
        extern int signal_deliver_regs(struct registers* regs);
        signal_deliver_regs(regs);
    }
}

/* Syscall giris/cikisinda donanim debug registerlarini izole et:
 * cekirdek icinde DR7 kapali; kullaniciya donerken gorevin DR0-3/DR7'si yuklenir. */
void syscall_handler(struct registers* regs) {
    task_dbg_cpu_clear();
    syscall_dispatch(regs);
    task_dbg_cpu_sync(task_current(), regs ? regs->cs : 0u);
}

void syscall_init(void) {
    // Tabloyu kur
    syscall_table[SYS_EXIT]  = sys_exit;
    syscall_table[SYS_WRITE] = sys_write;
    syscall_table[SYS_READ]  = sys_read;
    syscall_table[SYS_GETPID]= sys_getpid;
    syscall_table[SYS_YIELD] = sys_yield;
    syscall_table[SYS_GETTICKS] = sys_getticks;
    syscall_table[SYS_OPEN] = sys_open;
    syscall_table[SYS_CLOSE] = sys_close;
    syscall_table[SYS_FORK] = sys_fork;
    syscall_table[SYS_PIPE] = sys_pipe;
    syscall_table[SYS_SIGNAL] = sys_signal;
    syscall_table[SYS_EXEC] = sys_exec;
    syscall_table[SYS_NANOSLEEP] = sys_nanosleep;
    syscall_table[SYS_SEM_INIT] = sys_sem_init;
    syscall_table[SYS_SEM_WAIT] = sys_sem_wait;
    syscall_table[SYS_SEM_POST] = sys_sem_post;
    syscall_table[SYS_SEM_DESTROY] = sys_sem_destroy;
    syscall_table[SYS_KILL] = sys_kill;
    syscall_table[SYS_SIGRETURN] = sys_sigreturn;
    syscall_table[SYS_WAITPID] = sys_waitpid;
    syscall_table[SYS_MMAP] = (syscall_fn_t)sys_mmap_wrap;
    syscall_table[SYS_MUNMAP] = (syscall_fn_t)sys_munmap_wrap;
    syscall_table[SYS_NICE] = sys_nice;
    syscall_table[SYS_CLONE] = sys_clone;
    syscall_table[SYS_BLKREAD] = sys_blkread;
    syscall_table[SYS_BLKWRITE] = sys_blkwrite;
    syscall_table[SYS_BLKINFO] = sys_blkinfo;
    syscall_table[SYS_DFSAVE] = sys_dfsave;
    syscall_table[SYS_DFLOAD] = sys_dfload;
    syscall_table[SYS_INPUT] = sys_input;
    syscall_table[SYS_FBINFO] = sys_fbinfo;
    syscall_table[SYS_BRK] = sys_brk_wrap;
    syscall_table[SYS_FUTEX] = sys_futex_wrap;
    syscall_table[SYS_DUP2] = sys_dup2_wrap;
    syscall_table[SYS_GETUID] = sys_getuid_wrap;
    syscall_table[SYS_SETUID] = sys_setuid_wrap;
    syscall_table[SYS_GETGID] = sys_getgid_wrap;
    syscall_table[SYS_SETGID] = sys_setgid_wrap;
    syscall_table[SYS_CHMOD] = sys_chmod_wrap;
    syscall_table[SYS_GETGROUPS] = sys_getgroups_wrap;
    syscall_table[SYS_SETGROUPS] = sys_setgroups_wrap;
    syscall_table[SYS_CAPGET] = sys_capget_wrap;
    syscall_table[SYS_CAPSET] = sys_capset_wrap;
    syscall_table[SYS_SB_ALLOW] = sys_sb_allow_wrap; /* 23.5 */
    syscall_table[SYS_SB_DENY] = sys_sb_deny_wrap;
    syscall_table[SYS_SB_ON] = sys_sb_on_wrap;
    syscall_table[SYS_DOCNAME] = sys_docname_wrap; /* 29.4 */
    syscall_table[SYS_DOCDESC] = sys_docdesc_wrap;
    syscall_table[SYS_CAPAUDIT] = sys_capaudit_wrap; /* 37.7: audit günlüğü okuma */
    syscall_table[SYS_AUTH] = sys_auth_wrap; /* 37.3 */
    syscall_table[SYS_SYSLOG] = sys_syslog_wrap;
    syscall_table[SYS_UPTIME] = sys_uptime_wrap;
    syscall_table[SYS_TLS_SET] = sys_tls_set;
    syscall_table[SYS_TLS_GET] = sys_tls_get;
    syscall_table[SYS_DFMKDIR] = sys_dfmkdir;
    syscall_table[SYS_DFREMOVE] = sys_dfremove;
    syscall_table[SYS_DFTRUNCATE] = sys_dftruncate;
    syscall_table[SYS_DFSTAT] = sys_dfstat;
    syscall_table[SYS_DFLIST] = sys_dflist;
    syscall_table[SYS_DFCHECK] = sys_dfcheck;
    syscall_table[SYS_LSDIR] = sys_lsdir;
    syscall_table[SYS_VTSWITCH] = sys_vtswitch;
    syscall_table[SYS_TASKLIST] = sys_tasklist;
    syscall_table[SYS_REBOOT] = sys_reboot_wrap;
    syscall_table[SYS_SHUTDOWN] = sys_shutdown_wrap;
    /* 1.2/1.3 VFS + mount namespace */
    syscall_table[SYS_VOPEN]  = sys_vopen;
    syscall_table[SYS_VREAD]  = sys_vread;
    syscall_table[SYS_VWRITE] = sys_vwrite;
    syscall_table[SYS_VCLOSE] = sys_vclose;
    syscall_table[SYS_VMKDIR] = sys_vmkdir;
    syscall_table[SYS_VUNLINK]= sys_vunlink;
    syscall_table[SYS_VRMDIR] = sys_vrmdir;
    syscall_table[SYS_VLIST]  = sys_vlist;
    syscall_table[SYS_VSTAT]  = sys_vstat;
    syscall_table[SYS_VACL_SET] = sys_vacl_set;
    syscall_table[SYS_VACL_GET] = sys_vacl_get;
    syscall_table[SYS_VXATTR_SET] = sys_vxattr_set;
    syscall_table[SYS_VXATTR_GET] = sys_vxattr_get;
    syscall_table[SYS_VXATTR_LIST] = sys_vxattr_list;
    syscall_table[SYS_VXATTR_REMOVE] = sys_vxattr_remove;
    syscall_table[SYS_VACL_DEF_SET] = sys_vacl_def_set;
    syscall_table[SYS_VACL_DEF_GET] = sys_vacl_def_get;
    syscall_table[SYS_VMOUNT] = sys_vmount;
    syscall_table[SYS_VUMOUNT]= sys_vumount;
    syscall_table[SYS_MNTNS_UNSHARE] = sys_mntns_unshare;
    /* 5.2 soketler */
    syscall_table[SYS_SOCKET]  = sys_socket;
    syscall_table[SYS_BIND]    = sys_bind;
    syscall_table[SYS_LISTEN]  = sys_listen;
    syscall_table[SYS_ACCEPT]  = sys_accept;
    syscall_table[SYS_CONNECT] = sys_connect;
    syscall_table[SYS_SEND]    = sys_send;
    syscall_table[SYS_RECV]    = sys_recv;
    syscall_table[SYS_MPROTECT]= sys_mprotect;
    syscall_table[SYS_SECCOMP_SET] = sys_seccomp_set;
    syscall_table[SYS_SECCOMP_ON] = sys_seccomp_on;
    syscall_table[SYS_SECCOMP_MAP_CREATE] = sys_seccomp_map_create;
    syscall_table[SYS_SECCOMP_MAP_SET] = sys_seccomp_map_set;
    syscall_table[SYS_SECCOMP_MAP_GET] = sys_seccomp_map_get;
    syscall_table[SYS_SECCOMP_EVENT_GET] = sys_seccomp_event_get;
    syscall_table[SYS_SECCOMP_SUPERVISOR] = sys_seccomp_supervisor;
    syscall_table[SYS_SECCOMP_EVENT_WAIT] = sys_seccomp_event_wait;
    syscall_table[SYS_SECCOMP_EVENT_REPLY] = sys_seccomp_event_reply;
    syscall_table[SYS_SECCOMP_ATTACH] = sys_seccomp_attach;
    syscall_table[SYS_SECCOMP_EVENT_CANCEL] = sys_seccomp_event_cancel;
    syscall_table[SYS_PTRACE_GETREGS] = sys_ptrace_getregs;
    syscall_table[SYS_PTRACE_SETREGS] = sys_ptrace_setregs;
    syscall_table[SYS_PTRACE_PEEKDATA] = sys_ptrace_peekdata;
    syscall_table[SYS_PTRACE_POKEDATA] = sys_ptrace_pokedata;
    syscall_table[SYS_PTRACE_SINGLESTEP] = sys_ptrace_singlestep;
    syscall_table[SYS_PTRACE_PEEKUSER] = sys_ptrace_peekuser;
    syscall_table[SYS_PTRACE_POKEUSER] = sys_ptrace_pokeuser;
    seccomp_events_reset();
    seccomp_super_reset();
    syscall_table[SYS_LSM_TRANS_RULE] = sys_lsm_trans_rule;
    syscall_table[SYS_LSM_TRANS_APPLY] = sys_lsm_trans_apply;
    syscall_table[SYS_LSM_MLS_SET] = sys_lsm_mls_set;
    syscall_table[SYS_LSM_MLS_PATH] = sys_lsm_mls_path;
    syscall_table[SYS_LSM_MLS_RANGE_PATH] = sys_lsm_mls_range_path;
    syscall_table[SYS_LSM_MLS_RANGE_SET] = sys_lsm_mls_range_set;
    syscall_table[SYS_LSM_MLS_RANGE_GET] = sys_lsm_mls_range_get;
    syscall_table[SYS_LSM_TE_RULE] = sys_lsm_te_rule;
    syscall_table[SYS_LSM_PATH_TYPE] = sys_lsm_path_type;
    syscall_table[SYS_LSM_PROFILE_MODE] = sys_lsm_profile_mode;
    seccomp_maps_reset();
    syscall_table[SYS_LSM_RULE] = sys_lsm_rule;
    syscall_table[SYS_LSM_CLEAR] = sys_lsm_clear;
    syscall_table[SYS_LSM_TASK_RULE] = sys_lsm_task_rule;
    syscall_table[SYS_LSM_LABEL] = sys_lsm_label;
    syscall_table[SYS_LSM_CONTEXT] = sys_lsm_context;
    syscall_table[SYS_POLL] = sys_poll;
    syscall_table[SYS_SELECT] = sys_select;
    syscall_table[SYS_FCNTL] = sys_fcntl;
    syscall_table[SYS_SENDTO] = sys_sendto;
    syscall_table[SYS_RECVFROM] = sys_recvfrom;
    syscall_table[SYS_SELECT64] = sys_select64;
    memset(vfs_sfd_tab, 0, sizeof(vfs_sfd_tab));

    // int 0x80 handler'ı IDT'ye ekle - TRAP GATE, DPL=3 (user çağırabilir)
    extern void idt_set_gate(uint8_t num, uint32_t base, uint16_t sel, uint8_t flags);
    idt_set_gate(0x80, (uint32_t)syscall_stub, 0x08, 0xEE); // 0xEE = 11101110b: P=1, DPL=3, Type=0xE (32-bit interrupt/trap)

    // IDT'yi tekrar yükle? Gerek yok, idt_entries global ve idt_init sonrası yüklü
    // Ama idt_init'den sonra ekleme yaptıysak lidt tekrar çalıştırmalıyız
    // En güvenli: idt yüklendikten sonra syscall_init çağrılacak
    // Burada tekrar yükle
    extern void idt_flush(uint32_t ptr);
    extern struct idt_ptr idt_ptr_reg;
    idt_flush((uint32_t)&idt_ptr_reg);

    vga_puts("[6A] Syscall init (int 0x80, trap gate DPL=3)\n");
    serial_puts("[6A] Syscall init\n");
}
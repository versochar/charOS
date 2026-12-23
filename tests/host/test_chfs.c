/* chFS host testi - gerçek kernel/fs/chfs.c + sahte donanım/task katmanı.
 * Doğrular: uzun yol adları (24->255), dosya oluştur/yaz/oku/sil,
 * dizin, izin denetimi, truncate, ref_count ve yeniden adlandırma. */
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include <fs/vfs.h>
#include <fs/chfs.h>
#include <process/task.h>

/* ---- sahte task katmanı ---- */
static struct task fake_task;
struct task* task_current(void) { return &fake_task; }
int cpu_id_get(void) { return 0; }

/* ---- sahte çıktı/donanım ---- */
void vga_puts(const char* s) { (void)s; }
void vga_putc(char c) { (void)c; }
void vga_putdec(uint32_t v) { (void)v; }
void vga_puthex(uint32_t v) { (void)v; }
void serial_puts(const char* s) { (void)s; }
void serial_puthex(uint32_t v) { (void)v; }

/* ---- sahte pipe (fs_dup2 için) ---- */
void pipe_close_end(struct pipe* p, int is_write) { (void)p; (void)is_write; }

/* ---- sahte sanal dosya sistemi (/proc /sys /dev yolları) ---- */
int pfs_open(const char* path) { (void)path; return -1; }
int pfs_read(const char* path, int off, char* buf, int len) { (void)path; (void)off; (void)buf; (void)len; return -1; }
int pfs_write(const char* path, const char* buf, int len) { (void)path; (void)buf; (void)len; return -1; }

/* ---- test makroları ---- */
static int pass = 0, fail = 0;
#define CHECK(cond, msg) do { \
    if (cond) { printf("PASS %s\n", msg); pass++; } \
    else { printf("FAIL %s\n", msg); fail++; } \
} while (0)

static int read_all(int fd, char* out, int max) {
    int total = 0, n;
    while (total < max - 1 && (n = fs_read(fd, out + total, max - 1 - total)) > 0)
        total += n;
    out[total] = 0;
    return total;
}

int main(void) {
    memset(&fake_task, 0, sizeof(fake_task));
    fake_task.pid = 1;
    fake_task.uid = 0;
    fake_task.gid = 0;
    fake_task.caps = 0xFFFFFFFFu;

    chfs_init();

    /* 1. Temel oluştur/yaz/oku */
    int fd = fs_open("/hello", O_CREATE | O_RDWR);
    CHECK(fd >= 0, "create /hello");
    CHECK(fs_write(fd, "merhaba", 7) == 7, "write 7 bayt");
    fs_close(fd);

    fd = fs_open("/hello", O_RDONLY);
    char buf[64];
    int n = read_all(fd, buf, sizeof(buf));
    CHECK(n == 7 && memcmp(buf, "merhaba", 7) == 0, "read-back icerik");
    fs_close(fd);

    /* 2. Uzun yol adı (24 char sınırını aşan, 200 char) */
    char longpath[201];
    longpath[0] = '/';
    for (int i = 1; i < 200; i++) longpath[i] = 'a' + (i % 26);
    longpath[200] = 0;
    int lfd = fs_open(longpath, O_CREATE | O_RDWR);
    CHECK(lfd >= 0, "200-char yol adi olusturuldu (eski 24 siniri asildi)");
    if (lfd >= 0) {
        CHECK(fs_write(lfd, "long", 4) == 4, "uzun dosyaya yaz");
        fs_close(lfd);
        lfd = fs_open(longpath, O_RDONLY);
        n = read_all(lfd, buf, sizeof(buf));
        CHECK(n == 4 && memcmp(buf, "long", 4) == 0, "uzun dosyadan oku");
        fs_close(lfd);
        CHECK(fs_unlink(longpath) == 0, "uzun dosyayi sil");
    }

    /* 3. 255'ten uzun yol reddedilmeli (tasma yok) */
    char toopath[300];
    toopath[0] = '/';
    memset(toopath + 1, 'z', 298);
    toopath[299] = 0;
    CHECK(fs_open(toopath, O_CREATE | O_RDWR) < 0, "PATH_MAX asan yol reddedildi");

    /* 4. Dizin oluştur + listele */
    int di = fs_mkdir("/mydir");
    CHECK(di >= 0, "mkdir /mydir");
    struct fs_list_entry ents[FS_LIST_MAX];
    int cnt = chfs_list_dir("/", ents, FS_LIST_MAX);
    int found_dir = 0, found_hello = 0;
    for (int i = 0; i < cnt; i++) {
        if (!strcmp(ents[i].name, "mydir") && ents[i].is_dir) found_dir = 1;
        if (!strcmp(ents[i].name, "hello") && !ents[i].is_dir) found_hello = 1;
    }
    CHECK(found_dir, "listeleme: mydir dizin");
    CHECK(found_hello, "listeleme: hello dosya");

    /* 5. Truncate */
    CHECK(chfs_truncate("/hello") == 0, "truncate /hello");
    CHECK(chfs_get_size("/hello") == 0, "truncate boyut 0");

    /* 6. Yeniden adlandırma */
    CHECK(chfs_write_file("/orig", "abc", 3) == 3, "write_file /orig");
    CHECK(chfs_move("/orig", "/renamed") == 0, "move /orig -> /renamed");
    CHECK(chfs_get_size("/renamed") == 3 && chfs_get_size("/orig") < 0,
          "move sonrasi eski ad yok, yeni ad var");
    CHECK(chfs_move("/renamed", "/hello") == -2, "move var olan hedefe reddedildi");

    /* 7. İzinler: root olmayan uid erişemez (0600, farklı uid) */
    int pfd = fs_open("/secret", O_CREATE | O_RDWR);
    fs_write(pfd, "x", 1);
    fs_close(pfd);
    fs_chmod("/secret", 0600);
    fake_task.uid = 1000; fake_task.gid = 1000; fake_task.caps = 0;
    CHECK(fs_open("/secret", O_RDONLY) < 0, "baska uid 0600 dosyayi acamaz");
    fake_task.uid = 0; fake_task.gid = 0; fake_task.caps = 0xFFFFFFFFu;
    int sfd = fs_open("/secret", O_RDONLY);
    CHECK(sfd >= 0, "root muaf");
    if (sfd >= 0) fs_close(sfd);

    /* 7b. mode==0 okuma iznini atlatamaz (O_RDONLY sayilir) */
    {
        int mfd = fs_open("/mode0", O_CREATE | O_RDWR);
        fs_write(mfd, "gizli", 5);
        fs_close(mfd);
        fs_chmod("/mode0", 0600);
        fake_task.uid = 2000; fake_task.gid = 2000; fake_task.caps = 0;
        CHECK(fs_open("/mode0", 0) < 0, "mode=0 okuma iznini atlatamaz");
        fake_task.uid = 0; fake_task.gid = 0; fake_task.caps = 0xFFFFFFFFu;
    }

    /* 7c. Açıkken silme: POSIX semantiği - son close'a kadar veri yaşar */
    {
        int wfd = fs_open("/openun", O_CREATE | O_RDWR);
        fs_write(wfd, "canli", 5);
        int rfd = fs_open("/openun", O_RDONLY);
        CHECK(fs_unlink("/openun") == 0, "acik dosya unlink edildi");
        CHECK(fs_open("/openun", O_RDONLY) < 0, "unlink sonrasi isim yok");
        char ob[8];
        memset(ob, 0, sizeof(ob));
        int r = fs_read(rfd, ob, 5);
        CHECK(r == 5 && memcmp(ob, "canli", 5) == 0, "acik fd okumaya devam eder");
        fs_close(wfd);
        fs_close(rfd);
    }

    /* 8. fd tükenmesi: 16 fd sınırı */
    int fds[20];
    int got = 0;
    for (int i = 0; i < 20; i++) {
        fds[i] = fs_open("/hello", O_RDONLY);
        if (fds[i] >= 0) got++;
    }
    CHECK(got <= 16, "fd tablosu 16 ile sinirli");
    for (int i = 0; i < 20; i++) if (fds[i] >= 0) fs_close(fds[i]);

    printf("SONUC: %s (%d pass, %d fail)\n", fail ? "FAIL" : "TUMU PASS", pass, fail);
    return fail ? 1 : 0;
}

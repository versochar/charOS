/* chFS <-> VFS adaptörü host testi.
 * Gerçek chfs.c + vfs_core.c + chfs_vfs.c bağlanır; yalnız donanım/task
 * katmanı sahtelenir. VFS API'siyle chFS dosyaları üzerinde:
 * mkdir/create/write/read/O_TRUNC/O_APPEND/readdir/unlink/rmdir/izinler/
 * unlink-while-open (ref sayımı) doğrulanır. */
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include <fs/vfs_core.h>
#include <fs/vfs.h>
#include <fs/chfs.h>
#include <fs/chfs_vfs.h>
#include <process/task.h>

/* ---- sahte task katmanı (fs_create chfs_init uid/gid için çağırır) ---- */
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

/* ---- sahte pipe + sanal dosyalar (bağlama için) ---- */
void pipe_close_end(struct pipe* p, int is_write) { (void)p; (void)is_write; }
int pfs_open(const char* path) { (void)path; return -1; }
int pfs_read(const char* path, int off, char* buf, int len) { (void)path; (void)off; (void)buf; (void)len; return -1; }
int pfs_write(const char* path, const char* buf, int len) { (void)path; (void)buf; (void)len; return -1; }

/* chFS iç tablosu (yalnız unlink-sonrası serbest bırakma doğrulaması için) */
extern int inode_used[FS_MAX_FILES];

static int pass = 0, fail = 0;
#define CHECK(cond, msg) do { \
    if (cond) { printf("PASS %s\n", msg); pass++; } \
    else { printf("FAIL %s\n", msg); fail++; } \
} while (0)

static struct vfs_cred root = {0, 0};
static struct vfs_cred user = {1000, 1000};

static int slurp(const char* path, char* out, int max, struct vfs_cred cred) {
    struct vfs_file* f;
    int total = 0, n;
    if (vfs_open(path, VFS_O_RDONLY, cred, &f) != 0) return -1;
    while (total < max - 1 && (n = vfs_read(f, out + total, (uint32_t)(max - 1 - total))) > 0)
        total += n;
    out[total] = 0;
    vfs_close(f);
    return total;
}

int main(void) {
    memset(&fake_task, 0, sizeof(fake_task));
    fake_task.uid = 0;
    fake_task.gid = 0;

    chfs_init();
    CHECK(chfs_vfs_init() == 0, "chfs_vfs_init: kok mount");

    /* 1. mkdir + dosya oluştur/yaz/oku (VFS üzerinden) */
    CHECK(vfs_mkdir("/a", 0755, root) == 0, "vfs_mkdir /a");
    CHECK(vfs_mkdir("/a/b", 0755, root) == 0, "vfs_mkdir /a/b");
    {
        struct vfs_file* f;
        CHECK(vfs_open("/a/b/f", VFS_O_CREAT | VFS_O_RDWR, root, &f) == 0,
              "vfs_open O_CREAT /a/b/f");
        CHECK(vfs_write(f, "merhaba", 7) == 7, "vfs_write 7 bayt");
        CHECK(f->offset == 7, "offset yazimdan sonra 7");
        vfs_close(f);
    }
    {
        char buf[32];
        CHECK(slurp("/a/b/f", buf, sizeof(buf), root) == 7 && !memcmp(buf, "merhaba", 7),
              "vfs_read geri okundu");
    }

    /* 2. resolve türleri + chFS boyutu senkron */
    {
        struct vfs_inode* i = 0;
        CHECK(vfs_resolve("/a/b", root, &i) == 0 && (i->mode & VFS_S_IFMT) == VFS_S_IFDIR,
              "resolve dizin");
        vfs_inode_put(i);
        i = 0;
        CHECK(vfs_resolve("/a/b/f", root, &i) == 0 && (i->mode & VFS_S_IFMT) == VFS_S_IFREG &&
              i->size == 7, "resolve dosya + boyut 7");
        vfs_inode_put(i);
    }

    /* 3. readdir: kök, /a, /a/b */
    {
        char nm[VFS_NAME_MAX + 1]; int ty; int found_a = 0, found_b = 0, found_f = 0;
        for (uint32_t k = 0; ; k++) {
            if (vfs_readdir("/", k, nm, &ty, root) != 0) break;
            if (!strcmp(nm, "a") && ty == VFS_DT_DIR) found_a = 1;
        }
        CHECK(found_a, "readdir / -> a (dir)");
        for (uint32_t k = 0; ; k++) {
            if (vfs_readdir("/a", k, nm, &ty, root) != 0) break;
            if (!strcmp(nm, "b") && ty == VFS_DT_DIR) found_b = 1;
        }
        CHECK(found_b, "readdir /a -> b (dir)");
        for (uint32_t k = 0; ; k++) {
            if (vfs_readdir("/a/b", k, nm, &ty, root) != 0) break;
            if (!strcmp(nm, "f") && ty == VFS_DT_FILE) found_f = 1;
        }
        CHECK(found_f, "readdir /a/b -> f (file)");
    }

    /* 4. O_TRUNC: chFS boyutu gerçekten sıfırlanır */
    {
        struct vfs_file* f;
        CHECK(vfs_open("/a/b/f", VFS_O_RDWR | VFS_O_TRUNC, root, &f) == 0, "O_TRUNC ac");
        vfs_close(f);
        {
            struct vfs_inode* i = 0;
            vfs_resolve("/a/b/f", root, &i);
            CHECK(i && i->size == 0, "O_TRUNC boyut 0");
            if (i) vfs_inode_put(i);
        }
    }

    /* 5. O_APPEND */
    {
        struct vfs_file* f;
        vfs_open("/a/b/f", VFS_O_RDWR | VFS_O_APPEND, root, &f);
        vfs_write(f, "abc", 3);
        vfs_close(f);
        vfs_open("/a/b/f", VFS_O_RDWR | VFS_O_APPEND, root, &f);
        vfs_write(f, "de", 2);
        vfs_close(f);
        char buf[16];
        CHECK(slurp("/a/b/f", buf, sizeof(buf), root) == 5 && !memcmp(buf, "abcde", 5),
              "O_APPEND sona ekledi");
    }

    /* 6. izinler: 0600 dosyaya uid 1000 erişemez, root erişir */
    CHECK(fs_chmod("/a/b/f", 0600) == 0, "chmod 0600");
    {
        struct vfs_file* f;
        CHECK(vfs_open("/a/b/f", VFS_O_RDONLY, user, &f) != 0, "uid1000 0600 okuyamaz");
        CHECK(vfs_open("/a/b/f", VFS_O_RDONLY, root, &f) == 0, "root muaf");
        if (f) vfs_close(f);
    }
    /* dizin X izni: /priv 0700 -> uid1000 altındaki dosyaya giremez */
    CHECK(vfs_mkdir("/priv", 0700, root) == 0, "mkdir /priv 0700");
    {
        struct vfs_file* f;
        CHECK(vfs_open("/priv/x", VFS_O_CREAT | VFS_O_RDWR, root, &f) == 0, "root /priv/x olustur");
        vfs_close(f);
        CHECK(vfs_open("/priv/x", VFS_O_RDONLY, user, &f) != 0, "uid1000 /priv'e giremez");
    }

    /* 7. unlink-while-open: POSIX semantiği (chFS ref_count eşlemesi) */
    {
        int used_before = 0, used_open = 0, used_after = 0;
        for (int i = 0; i < FS_MAX_FILES; i++) used_before += inode_used[i] ? 1 : 0;
        {
            struct vfs_file* w; struct vfs_file* r;
            char ob[8];
            CHECK(vfs_open("/openf", VFS_O_CREAT | VFS_O_RDWR, root, &w) == 0, "create /openf");
            CHECK(vfs_write(w, "canli", 5) == 5, "write /openf");
            CHECK(vfs_open("/openf", VFS_O_RDONLY, root, &r) == 0, "reopen /openf");
            CHECK(vfs_unlink("/openf", root) == 0, "acikken unlink basarili");
            {
                struct vfs_inode* i = 0;
                CHECK(vfs_resolve("/openf", root, &i) != 0, "unlink sonrasi isim yok");
            }
            for (int i = 0; i < FS_MAX_FILES; i++) used_open += inode_used[i] ? 1 : 0;
            memset(ob, 0, sizeof(ob));
            CHECK(vfs_read(r, ob, 5) == 5 && !memcmp(ob, "canli", 5),
                  "acik fd okumaya devam eder");
            vfs_close(w);
            vfs_close(r);
        }
        for (int i = 0; i < FS_MAX_FILES; i++) used_after += inode_used[i] ? 1 : 0;
        /* unlink açıkken inode tabloda kalır (bir fazla), son close'ta düşer */
        CHECK(used_open == used_before + 1, "unlink acikken inode tabloda kaldi");
        CHECK(used_after == used_before, "son close'ta chFS inode serbest birakildi");
    }

    /* 8. dizin silme kuralları */
    CHECK(vfs_unlink("/a/b", root) != 0, "dizin unlink reddedildi");
    CHECK(vfs_mkdir("/empty", 0755, root) == 0, "mkdir /empty");
    CHECK(vfs_rmdir("/a", root) != 0, "dolu dizin rmdir reddedildi");
    CHECK(vfs_rmdir("/empty", root) == 0, "bos dizin rmdir basarili");
    {
        struct vfs_inode* i = 0;
        CHECK(vfs_resolve("/empty", root, &i) != 0, "rmdir sonrasi /empty yok");
    }
    CHECK(vfs_rmdir("/a/b/f", root) != 0, "rmdir dosya uzerinde reddedildi");
    CHECK(vfs_unlink("/a/b/f", root) == 0, "dosya silindi (unlink)");
    {
        struct vfs_inode* i = 0;
        CHECK(vfs_resolve("/a/b/f", root, &i) != 0, "silindikten sonra yok");
    }

    /* 9. uzun yol adı (VFS -> chFS FS_MAX_PATH) */
    {
        char longp[120];
        char buf[16];
        longp[0] = '/';
        for (int i = 1; i < 100; i++) longp[i] = 'a' + (i % 26);
        longp[100] = 0;
        struct vfs_file* f;
        CHECK(vfs_open(longp, VFS_O_CREAT | VFS_O_RDWR, root, &f) == 0, "100-char yol olustu");
        if (f) {
            vfs_write(f, "uzun", 4);
            vfs_close(f);
            CHECK(slurp(longp, buf, sizeof(buf), root) == 4 && !memcmp(buf, "uzun", 4),
                  "uzun yoldan okundu");
            CHECK(vfs_unlink(longp, root) == 0, "uzun yol silindi");
        }
    }

    /* 10. olmayan ebeveynde O_CREAT reddi; sınırlar */
    {
        struct vfs_file* f;
        CHECK(vfs_open("/yokdir/x", VFS_O_CREAT | VFS_O_RDWR, root, &f) != 0,
              "olmayan ebeveynde O_CREAT reddedildi");
        struct vfs_inode* i = 0;
        CHECK(vfs_resolve("/../a", root, &i) == 0, ".. normalize (kök üstü kök)");
        if (i) vfs_inode_put(i);
    }

    printf("SONUC: %s (%d pass, %d fail)\n", fail ? "FAIL" : "TUMU PASS", pass, fail);
    return fail ? 1 : 0;
}

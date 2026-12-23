/* 1.2/1.3: diskfs <-> VFS adaptörü host testi.
 * Gerçek diskfs.c + vfs_core.c + diskfs_vfs.c, RAM-disk blok katmanı üzerinde.
 * Doğrular: /disk mount, dosya create/write/read/append/trunc, dizin
 * mkdir/readdir/rmdir/unlink, stat/boyut, izin reddi ve VFS readdir. */
#include <stdio.h>
#include <string.h>
#include <stdint.h>
#include <fs/vfs_core.h>
#include <fs/diskfs.h>
#include <fs/diskfs_vfs.h>

#define DISK_SECTORS 8192
static uint8_t ramdisk[DISK_SECTORS * 512];
int blk_present(void) { return 1; }
uint32_t blk_capacity(void) { return DISK_SECTORS; }
int blk_read(uint32_t lba, void* buf) {
    if (lba >= DISK_SECTORS) return -1;
    memcpy(buf, ramdisk + (size_t)lba * 512, 512);
    return 0;
}
int blk_write(uint32_t lba, const void* buf) {
    if (lba >= DISK_SECTORS) return -1;
    memcpy(ramdisk + (size_t)lba * 512, buf, 512);
    return 0;
}
int nvme_present(void) { return 0; }
int nvme_read_sector(uint64_t lba, void* buf) { (void)lba; (void)buf; return -1; }
int nvme_write_sector(uint64_t lba, const void* buf) { (void)lba; (void)buf; return -1; }
uint64_t nvme_capacity_sectors(void) { return 0; }
struct gpt_part;
int gpt_scan_nvme(void) { return -1; }
const struct gpt_part* gpt_cached(int* n) { if (n) *n = 0; return 0; }
int gpt_find_charos(const struct gpt_part* parts, int n) { (void)parts; (void)n; return -1; }
void vga_puts(const char* s) { (void)s; }
void vga_putc(char c) { (void)c; }
void vga_putdec(uint32_t v) { (void)v; }
void vga_puthex(uint32_t v) { (void)v; }
void serial_puts(const char* s) { (void)s; }
void serial_puthex(uint32_t v) { (void)v; }

static int pass = 0, fail = 0;
#define CHECK(c, m) do { if (c) { printf("PASS %s\n", m); pass++; } \
                         else { printf("FAIL %s\n", m); fail++; } } while (0)

static struct vfs_cred root = {0, 0};
static struct vfs_cred user = {1000, 1000};

static int slurp(const char* path, char* out, int max) {
    struct vfs_file* f;
    int total = 0, n;
    if (vfs_open(path, VFS_O_RDONLY, root, &f) != 0) return -1;
    while (total < max - 1 && (n = vfs_read(f, out + total, (uint32_t)(max - 1 - total))) > 0)
        total += n;
    out[total] = 0;
    vfs_close(f);
    return total;
}

int main(void) {
    memset(ramdisk, 0, sizeof(ramdisk));
    CHECK(diskfs_format_at(0, DISK_SECTORS) == 0, "diskfs format_at");
    CHECK(diskfs_mount_at(0, DISK_SECTORS) == 0, "diskfs mount_at");
    vfs_init();
    CHECK(diskfs_vfs_init() == 0, "diskfs_vfs_init /disk mount");

    struct vfs_inode* i = 0;
    CHECK(vfs_resolve("/disk", root, &i) == 0 &&
          (i->mode & VFS_S_IFMT) == VFS_S_IFDIR, "/disk dizin cozuldu");
    if (i) vfs_inode_put(i);

    struct vfs_file* f = 0;
    CHECK(vfs_open("/disk/a.txt", VFS_O_CREAT | VFS_O_RDWR, root, &f) == 0, "create /disk/a.txt");
    CHECK(f && vfs_write(f, "merhaba", 7) == 7, "write 7 bayt");
    CHECK(f && vfs_write(f, " dunya", 6) == 6, "append 6 bayt");
    if (f) vfs_close(f);

    char buf[64];
    CHECK(slurp("/disk/a.txt", buf, sizeof(buf)) == 13 &&
          memcmp(buf, "merhaba dunya", 13) == 0, "read geri 13 bayt");

    CHECK(vfs_mkdir("/disk/sub", 0755, root) == 0, "mkdir /disk/sub");
    CHECK(vfs_open("/disk/sub/b", VFS_O_CREAT | VFS_O_RDWR, root, &f) == 0, "create /disk/sub/b");
    if (f) { CHECK(vfs_write(f, "abc", 3) == 3, "write /disk/sub/b"); vfs_close(f); }
    CHECK(slurp("/disk/sub/b", buf, sizeof(buf)) == 3 && !memcmp(buf, "abc", 3),
          "read /disk/sub/b");

    /* readdir */
    {
        char nm[VFS_NAME_MAX + 1]; int ty;
        int seen_a = 0, seen_sub = 0;
        for (uint32_t k = 0; ; k++) {
            if (vfs_readdir("/disk", k, nm, &ty, root) != 0) break;
            if (!strcmp(nm, "a.txt") && ty == VFS_DT_FILE) seen_a = 1;
            if (!strcmp(nm, "sub") && ty == VFS_DT_DIR) seen_sub = 1;
        }
        CHECK(seen_a && seen_sub, "readdir /disk a.txt + sub/dir");
        int seen_b = 0;
        for (uint32_t k = 0; ; k++) {
            if (vfs_readdir("/disk/sub", k, nm, &ty, root) != 0) break;
            if (!strcmp(nm, "b") && ty == VFS_DT_FILE) seen_b = 1;
        }
        CHECK(seen_b, "readdir /disk/sub b");
    }

    /* stat boyut */
    CHECK(vfs_resolve("/disk/a.txt", root, &i) == 0 && i->size == 13, "resolve a.txt boyut 13");
    if (i) vfs_inode_put(i);

    /* O_TRUNC */
    CHECK(vfs_open("/disk/a.txt", VFS_O_RDWR | VFS_O_TRUNC, root, &f) == 0, "O_TRUNC ac");
    if (f) vfs_close(f);
    CHECK(slurp("/disk/a.txt", buf, sizeof(buf)) == 0, "trunc sonrasi bos");

    /* yeni dosya yazma (offset 4, zero-fill) */
    CHECK(vfs_open("/disk/sparse", VFS_O_CREAT | VFS_O_RDWR, root, &f) == 0, "create sparse");
    if (f) { vfs_close(f); }
    CHECK(vfs_mkdir("/disk/sub", 0755, root) != 0, "ayni dizin tekrar reddedildi");
    CHECK(vfs_unlink("/disk/sub", root) != 0, "dolu dizin unlink reddedildi");
    CHECK(vfs_rmdir("/disk/sub", root) != 0, "dolu dizin rmdir reddedildi");
    CHECK(vfs_unlink("/disk/sub/b", root) == 0, "unlink /disk/sub/b");
    CHECK(vfs_rmdir("/disk/sub", root) == 0, "rmdir /disk/sub");

    /* izin: user (uid 1000) root sahipli 0644 dosyaya yazamaz */
    CHECK(vfs_resolve("/disk/a.txt", root, &i) == 0 && i->uid == 0, "dosya sahibi root");
    if (i) vfs_inode_put(i);
    CHECK(vfs_open("/disk/a.txt", VFS_O_RDWR, user, &f) != 0, "user yazma izni yok");
    CHECK(vfs_open("/disk/a.txt", VFS_O_RDONLY, user, &f) == 0, "user okuma izni var");
    if (f) vfs_close(f);

    /* VFS dosya sistemi disk kalıcılığı (df_check hala temiz) */
    CHECK(df_check() == 0, "df_check temiz");

    /* 1.4b: diskfs kalici ACL + zincir + remount + journal temizligi */
    {
        struct vfs_acl_entry ents[5] = {
            {VFS_ACL_USER_OBJ, 0, VFS_R | VFS_W},
            {VFS_ACL_USER, 1000, VFS_R},
            {VFS_ACL_GROUP_OBJ, 0, 0},
            {VFS_ACL_MASK, 0, VFS_R},
            {VFS_ACL_OTHER, 0, 0},
        };
        struct vfs_inode* ai = 0;
        CHECK(vfs_resolve("/disk/a.txt", root, &ai) == 0 && ai != 0, "ACL: a.txt inode");
        if (ai) {
            ai->mode = VFS_S_IFREG | 0600;
            CHECK(vfs_acl_set(ai, ents, 5) == 0, "ACL: diskfs set (callback)");
            struct vfs_acl_entry got[VFS_ACL_MAX];
            CHECK(vfs_acl_get(ai, got, VFS_ACL_MAX) == 5 &&
                  got[1].tag == VFS_ACL_USER && got[1].id == 1000 &&
                  got[1].perm == VFS_R, "ACL: vfs_acl_get");
            vfs_inode_put(ai);
        }
        struct vfs_acl_entry dgot[VFS_ACL_MAX];
        CHECK(df_acl_get("/a.txt", dgot, VFS_ACL_MAX) == 5 &&
              dgot[1].tag == VFS_ACL_USER && dgot[1].perm == VFS_R,
              "ACL: df_acl_get diskten");
        CHECK(df_check() == 0, "ACL: df_check (acl zinciri referansli)");
        CHECK(diskfs_recover() == 0, "ACL: journal commit sonrasi recover temiz");

        /* zincir kapasitesi: 4 kayit/sektor; 5 ek dosya -> 2 sektor */
        for (int k = 1; k <= 5; k++) {
            char path[32];
            const char* nm = "ac1";
            /* path olustur: /disk/ac1 .. /disk/ac5 */
            int p = 0;
            const char* pre = "/disk/ac";
            while (pre[p]) { path[p] = pre[p]; p++; }
            path[p++] = (char)('0' + k);
            path[p] = 0;
            (void)nm;
            CHECK(vfs_open(path, VFS_O_CREAT | VFS_O_RDWR, root, &f) == 0, "ACL: yardimci dosya");
            if (f) vfs_close(f);
            struct vfs_inode* ci = 0;
            CHECK(vfs_resolve(path, root, &ci) == 0 && ci != 0, "ACL: yardimci inode");
            if (ci) {
                CHECK(vfs_acl_set(ci, ents, 5) == 0, "ACL: zincir set");
                vfs_inode_put(ci);
            }
        }
        CHECK(df_check() == 0, "ACL: coklu sektor zinciri tutarli");

        /* yeniden mount + VFS vnode havuzu sifirlama (reboot benzetimi) */
        CHECK(diskfs_mount_at(0, DISK_SECTORS) == 0, "ACL: remount diskfs");
        vfs_init();
        CHECK(diskfs_vfs_init() == 0, "ACL: vfs remount /disk");
        struct vfs_inode* ri = 0;
        CHECK(vfs_resolve("/disk/a.txt", root, &ri) == 0 && ri != 0, "ACL: remount sonrasi inode");
        if (ri) {
            struct vfs_cred u1000 = {1000, 1000};
            CHECK(ri->acl_count == 5, "ACL: remount sonrasi acl_count=5");
            CHECK(vfs_can(ri, u1000, VFS_R) == 0, "ACL: remount sonrasi user R");
            CHECK(vfs_can(ri, u1000, VFS_W) != 0, "ACL: remount sonrasi user W red");
            CHECK(vfs_acl_clear(ri) == 0, "ACL: kalici clear (callback)");
            vfs_inode_put(ri);
        }
        CHECK(df_acl_get("/a.txt", dgot, VFS_ACL_MAX) == 0,
              "ACL: clear diskte de kaldirildi");
        int ac5ok = 1;
        for (int k = 1; k <= 5; k++) {
            char path[32]; int p = 0; const char* pre = "/ac";
            while (pre[p]) { path[p] = pre[p]; p++; }
            path[p++] = (char)('0' + k); path[p] = 0;
            if (df_acl_get(path, dgot, VFS_ACL_MAX) != 5) ac5ok = 0;
        }
        CHECK(ac5ok, "ACL: 5 yardimci dosyanin ACL'i remount sonrasi korundu");
        CHECK(df_check() == 0 && diskfs_recover() == 0, "ACL: remount sonrasi fsck/journal temiz");
    }

    /* 1.4c: kalici xattr + default ACL + kalitim + remount */
    {
        struct vfs_file* f2 = 0;
        CHECK(vfs_mkdir("/disk/xd", 0755, root) == 0, "xattr: /disk/xd mkdir");
        struct vfs_inode* xd = 0;
        CHECK(vfs_resolve("/disk/xd", root, &xd) == 0 && xd != 0, "xattr: xd inode");
        if (xd) {
            CHECK(vfs_xattr_set(xd, "user.persist", "kalici", 6) == 0, "xattr: user.persist set");
            struct vfs_acl_entry def[5] = {
                {VFS_ACL_USER_OBJ, 0, VFS_R | VFS_W | VFS_X},
                {VFS_ACL_USER, 1000, VFS_R | VFS_W},
                {VFS_ACL_GROUP_OBJ, 0, 0},
                {VFS_ACL_MASK, 0, VFS_R | VFS_W},
                {VFS_ACL_OTHER, 0, VFS_R},
            };
            CHECK(vfs_default_acl_set(xd, def, 5) == 0, "xattr: default ACL set");
            vfs_inode_put(xd);
        }
        CHECK(vfs_open("/disk/xd/f", VFS_O_CREAT | VFS_O_RDWR, root, &f2) == 0,
              "xattr: kalitim dosyasi create");
        if (f2) vfs_close(f2);
        CHECK(vfs_mkdir("/disk/xd/sub", 0755, root) == 0, "xattr: kalitim alt dizin");
        struct vfs_inode* fi = 0;
        CHECK(vfs_resolve("/disk/xd/f", root, &fi) == 0 && fi != 0, "xattr: kalitim dosya inode");
        if (fi) {
            struct vfs_cred u1000 = {1000, 1000};
            CHECK(fi->acl_count == 5 && vfs_can(fi, u1000, VFS_R) == 0 &&
                  vfs_can(fi, u1000, VFS_W) != 0,
                  "xattr: dosya default ACL kalitti (mode maskeli R)");
            vfs_inode_put(fi);
        }
        struct vfs_inode* si = 0;
        CHECK(vfs_resolve("/disk/xd/sub", root, &si) == 0 && si != 0, "xattr: alt dizin inode");
        if (si) {
            CHECK(si->acl_default_count == 5 && si->acl_count == 5,
                  "xattr: alt dizin access+default kalitti");
            vfs_inode_put(si);
        }
        /* yeniden mount */
        CHECK(diskfs_mount_at(0, DISK_SECTORS) == 0, "xattr: remount diskfs");
        vfs_init();
        CHECK(diskfs_vfs_init() == 0, "xattr: remount vfs /disk");
        struct vfs_inode* rx = 0;
        CHECK(vfs_resolve("/disk/xd", root, &rx) == 0 && rx != 0, "xattr: remount xd inode");
        if (rx) {
            uint8_t v[VFS_XATTR_VALUE_MAX]; uint32_t vl = sizeof(v);
            CHECK(vfs_xattr_get(rx, "user.persist", v, &vl) == 0 && vl == 6 &&
                  memcmp(v, "kalici", 6) == 0, "xattr: remount sonrasi user.persist");
            struct vfs_acl_entry dg[VFS_ACL_MAX];
            CHECK(vfs_default_acl_get(rx, dg, VFS_ACL_MAX) == 5 &&
                  dg[1].tag == VFS_ACL_USER && dg[1].id == 1000 && dg[1].perm == (VFS_R | VFS_W),
                  "xattr: remount sonrasi default ACL");
            CHECK(vfs_xattr_remove(rx, "user.persist") == 0, "xattr: remove persist");
            CHECK(vfs_default_acl_clear(rx) == 0, "xattr: default ACL clear");
            vfs_inode_put(rx);
        }
        CHECK(df_xattr_get("/xd", "user.persist", 0, &(uint32_t){0}) != 0,
              "xattr: diskte de silindi");
        CHECK(df_check() == 0 && diskfs_recover() == 0,
              "xattr: remount sonrasi fsck/journal temiz");
    }

    printf("SONUC: %s (%d pass, %d fail)\n", fail ? "FAIL" : "TUMU PASS", pass, fail);
    return fail ? 1 : 0;
}
